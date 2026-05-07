# Parallel File Deduplication Tool

A C program that detects duplicate chunks in a file using hashing and multithreading. This project was built for an operating systems course and focuses on improving performance through pthreads, batching, and workload balancing.

## Technologies Used

- C
- pthreads
- Linux
- OpenSSL SHA-512
- Makefile

## Features

- Splits an input file into fixed-size chunks
- Uses SHA-512 based hashing to compare chunks
- Processes chunks in parallel using pthreads
- Stores previously seen hashes in a custom hash table
- Outputs a binary-style result showing whether each chunk is unique or duplicated

## What I Learned

This project helped me practice low-level C programming, memory management, multithreading, file I/O, hashing, and performance testing in a Linux environment.

## How to Build

```bash
make
```

## How to Run

```bash
./project2 input.txt 4 output.txt
```

## Example Output

```bash
cat out.txt
```

## Notes

The compiled executable is not included in this repository. Run `make` to build the project locally.
