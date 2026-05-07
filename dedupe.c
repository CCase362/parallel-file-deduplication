#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <pthread.h>

#include "hash_functions.h"

/*
    We tested different thread counts and this worked best overall.
*/
#define NUM_THREADS 7

/*
    We tested different batch size, initial size wass too big and reduced to avoid memory issues and still keep good performance.
*/
#define CHUNKS_PER_BATCH 8192

/*
    Compare two hashes byte by byte.
    Return 1 if they match, otherwise return 0.
*/
int compare_hashes(unsigned char *a, unsigned char *b, int n) {
    for(int i = 0; i < n; i++) {
        if(a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

/*
    Use part of the digest to choose a starting position in the seen table.
*/
unsigned long hash_index_from_digest(unsigned char *digest, unsigned long table_size) {
    unsigned long value = 1469598103934665603UL;

    for(int i = 0; i < 8; i++) {
        value ^= (unsigned long)digest[i];
        value *= 1099511628211UL;
    }

    return value % table_size;
}

/*
    Create a larger seen table and place the stored hashes into it again.
*/
unsigned char **resize_seen_table(unsigned char **old_table, unsigned long old_size, unsigned long new_size) {
    unsigned char **new_table = (unsigned char **)calloc(new_size, sizeof(unsigned char *));
    assert(new_table != NULL);

    for(unsigned long i = 0; i < old_size; i++) {
        if(old_table[i] != NULL) {
            unsigned long pos = hash_index_from_digest(old_table[i], new_size);

            while(new_table[pos] != NULL) {
                pos = (pos + 1) % new_size;
            }

            new_table[pos] = old_table[i];
        }
    }

    free(old_table);
    return new_table;
}

/*
    Information passed to each worker thread for one batch.
*/
typedef struct {
    char *buffer;
    unsigned char **hashes;
    int chunk_size;
    int start_index;
    int end_index;
} thread_data;

/*
    Hash every chunk assigned to this thread.
*/
void *hash_worker(void *arg) {
    thread_data *data = (thread_data *)arg;

    for(int i = data->start_index; i < data->end_index; i++) {
        char *chunk_ptr = data->buffer + ((long)i * data->chunk_size);
        data->hashes[i] = calculate_sha512((unsigned char *)chunk_ptr, data->chunk_size);
    }

    return NULL;
}

// Function name: dedupe
// Description:   Computes a hash for each chunk of the input file, and uses
//                those hashes to determine which chunks are duplicates.
void dedupe(char *filename, int chunk_size, char *output) {
    FILE *fp;
    int hash_size = size_sha512();

    /*
        Open the file and count how many full chunks it contains.
        Any remaining bytes smaller than one chunk are ignored.
    */
    fp = fopen(filename, "r");
    assert(fp != NULL);

    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    int n_hashes = (int)(file_size / chunk_size);

    /*
        Store the final result as characters:
        '0' means the chunk appears for the first time,
        '1' means the chunk matches an earlier chunk.
    */
    char *mask = (char *)malloc((n_hashes + 1) * sizeof(char));
    assert(mask != NULL);

    /*
        Keep track of hashes that have already appeared.
        Pre-size the table to reduce resizing during execution.
    */
    unsigned long seen_size = 1024;
    while(seen_size < (unsigned long)(n_hashes * 2 + 1)) {
        seen_size *= 2;
    }

    unsigned char **seen_table = (unsigned char **)calloc(seen_size, sizeof(unsigned char *));
    assert(seen_table != NULL);
    unsigned long seen_count = 0;

    /*
        Reuse one buffer for the current batch of file data,
        and one array of hash pointers for the batch results.
    */
    long max_batch_bytes = (long)CHUNKS_PER_BATCH * chunk_size;
    char *buffer = (char *)malloc(max_batch_bytes);
    assert(buffer != NULL);

    unsigned char **hashes = (unsigned char **)malloc(CHUNKS_PER_BATCH * sizeof(unsigned char *));
    assert(hashes != NULL);

    int processed = 0;

    while(processed < n_hashes) {
        /*
            Most batches use the fixed batch size.
            The last batch may contain fewer chunks.
        */
        int chunks_this_batch = CHUNKS_PER_BATCH;
        if(processed + chunks_this_batch > n_hashes) {
            chunks_this_batch = n_hashes - processed;
        }

        long bytes_this_batch = (long)chunks_this_batch * chunk_size;

        /*
            Read the current batch into memory.
        */
        size_t got = fread(buffer, sizeof(char), bytes_this_batch, fp);
        assert(got == (size_t)bytes_this_batch);

        /*
            Split the current batch across the worker threads.
        */
        pthread_t threads[NUM_THREADS];
        thread_data infos[NUM_THREADS];

        int per_thread = chunks_this_batch / NUM_THREADS;
        int extra = chunks_this_batch % NUM_THREADS;
        int start = 0;

        for(int t = 0; t < NUM_THREADS; t++) {
            int amount = per_thread;
            if(t < extra) {
                amount++;
            }

            infos[t].buffer = buffer;
            infos[t].hashes = hashes;
            infos[t].chunk_size = chunk_size;
            infos[t].start_index = start;
            infos[t].end_index = start + amount;

            pthread_create(&threads[t], NULL, hash_worker, &infos[t]);

            start += amount;
        }

        /*
            Wait until all hashes for this batch are ready.
        */
        for(int t = 0; t < NUM_THREADS; t++) {
            pthread_join(threads[t], NULL);
        }

        /*
            Process the hashes in the original chunk order so the
            output matches the expected meaning.
        */
        for(int i = 0; i < chunks_this_batch; i++) {
            unsigned char *current_hash = hashes[i];
            unsigned long pos = hash_index_from_digest(current_hash, seen_size);
            int found = 0;
            unsigned long probes = 0;

            /*
                Search the seen table starting at the chosen slot.
            */
            while(seen_table[pos] != NULL) {
                if(compare_hashes(seen_table[pos], current_hash, hash_size)) {
                    found = 1;
                    break;
                }

                pos = (pos + 1) % seen_size;
                probes++;

                /*
                    Expand table if needed.
                */
                if(probes >= seen_size) {
                    unsigned long new_size = seen_size * 2;
                    seen_table = resize_seen_table(seen_table, seen_size, new_size);
                    seen_size = new_size;
                    pos = hash_index_from_digest(current_hash, seen_size);
                    probes = 0;
                }
            }

            if(found) {
                mask[processed + i] = '1';
                free(current_hash);
            } else {
                mask[processed + i] = '0';
                seen_table[pos] = current_hash;
                seen_count++;

                /*
                    Grow the seen table if it gets too full.
                */
                if(seen_count * 10 > seen_size * 7) {
                    unsigned long new_size = seen_size * 2;
                    seen_table = resize_seen_table(seen_table, seen_size, new_size);
                    seen_size = new_size;
                }
            }
        }

        processed += chunks_this_batch;
    }

    fclose(fp);

    /*
        Add string terminator for printing.
    */
    mask[n_hashes] = '\0';

    fp = fopen(output, "w");
    assert(fp != NULL);

    fprintf(fp, "%s\n", mask);

    fclose(fp);

    /*
        Free all allocated memory.
    */
    free(mask);
    free(buffer);
    free(hashes);

    for(unsigned long i = 0; i < seen_size; i++) {
        if(seen_table[i] != NULL) {
            free(seen_table[i]);
        }
    }
    free(seen_table);
}