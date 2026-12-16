# LibraryHooking

A heap error detector for Linux, loaded with `LD_PRELOAD`.

It interposes `malloc`, `calloc`, `realloc` and `free` in any dynamically
linked program, without recompiling it, and reports at exit:

- **Memory leaks**: blocks still allocated when the program ends.
- **Double frees**: `free` or `realloc` of a block that was already freed.
- **Invalid frees**: `free` or `realloc` of a pointer that was never
  allocated (a stack address, a global, a pointer into the middle of a block).

Double and invalid frees are reported when they happen and are never passed to
the C library, which would abort the program or corrupt the heap.

## Requirements

- Linux on x86_64
- GCC or Clang with C11 support
- GNU Make
- glibc or musl

## Building

```sh
make
```

This produces `build/dl_hook.so` and the test programs in `build/tests/`.

## Usage

Preload the library when running the program to analyze:

```sh
LD_PRELOAD=./build/dl_hook.so ./program [args...]
```

The program runs normally. Errors are written to `stderr` as they are
detected, and a summary is printed when the program exits:

```
Double free of: 0x55d0c3a1b2a0
Invalid free of: 0x7ffd3a1b2c40
LEAK SUMMARY: leaked_blocks=3 leaked_bytes=1792 double_free=1 invalid_free=1
```

`leaked_blocks` and `leaked_bytes` count the blocks that were never freed and
the sum of their requested sizes. When everything is clean, the summary is
followed by `No leaks detected :)`.

The report is produced by a library destructor, so it is printed when the
program returns from `main` or calls `exit`, but not if it is killed by a
signal or ends with `_exit` or `abort`.

## Tests

```sh
make test
```

Each program in `tests/` declares the summary it expects in its first line:

```c
// EXPECT: leaked_blocks=3 leaked_bytes=1792 double_free=0 invalid_free=0
```

`scripts/run_tests.sh` runs every test with the detector preloaded and passes
it only if it exits with status 0 and its `LEAK SUMMARY` matches the
expectation. Logs are kept in `build/test-logs/`.

The script can also run a single test, repeat it, or change the time limit:

```sh
./scripts/run_tests.sh build/dl_hook.so build/tests test_realloc
REPEAT=50 ./scripts/run_tests.sh build/dl_hook.so build/tests test_concurrency
TIMEOUT=10 make test
```

| Test | Checks |
|---|---|
| `test_no_leaks` | Allocations that are all freed |
| `test_fixed_leaks` | Three known leaks |
| `test_double_free` | A block freed twice |
| `test_invalid_free` | Frees of stack, global and interior pointers |
| `test_calloc` | Zeroing, `n * size` overflow, recorded size |
| `test_realloc` | `realloc(NULL, n)`, growing, shrinking, failure |
| `test_concurrency` | Eight threads allocating and freeing at once |
| `test_fork` | `fork` while another thread holds the table lock |

## How it works

- **Interposition.** The dynamic linker resolves `malloc` and the other
  functions to the first definition it finds; `LD_PRELOAD` puts this library
  first. The real functions are obtained with `dlsym(RTLD_NEXT, ...)`.
- **Lazy resolution.** The real functions are resolved on the first call to
  any hook, so allocations made before the library's constructor runs (for
  example, by another preloaded library) are handled. While `dlsym` itself
  allocates, requests are served from a small static buffer.
- **Reentrancy guard.** A per-thread flag lets calls made from inside a hook
  (for example, musl's `calloc` calling `malloc`) go straight to the C
  library without being tracked twice.
- **Tracking.** Live blocks are kept in an open-addressing hash table
  allocated with `mmap`. Freed entries remain as tombstones, which is what
  allows double frees to be told apart from invalid ones.
- **Threads and fork.** The table is protected by a mutex. Lookups and state
  changes happen under a single lock, and the real `free` is only called after
  the entry is marked as freed. `pthread_atfork` handlers keep the lock usable
  in child processes.
- **No stdio.** Output uses `write(2)` through a small formatter, since stdio
  may allocate memory or take locks inside the allocator.
- **Dynamic linker allocations.** On glibc, the dynamic linker allocates the
  TLS table of each thread with `calloc`, and finished threads keep it in a
  stack cache. These blocks are tracked but not reported as leaks.

## Limitations

- Only dynamically linked programs: `LD_PRELOAD` has no effect on static
  binaries.
- `posix_memalign`, `aligned_alloc`, `memalign`, `valloc` and `pvalloc` are not
  intercepted yet. Blocks allocated with them are reported as invalid frees
  when freed.
- A leak is any block not freed at exit. Memory is not scanned for remaining
  pointers, so the report does not distinguish between unreachable blocks and
  blocks still referenced from global variables.
- The report does not show where each leaked block was allocated.

## Roadmap

Planned, not implemented yet:

- Interception of the aligned allocation family (`posix_memalign`,
  `aligned_alloc`, `memalign`, `valloc`, `pvalloc`), `reallocarray` and
  `malloc_usable_size`.
- Call-site attribution: record where each block was allocated and show it
  in the report as `object+offset`, resolvable with `addr2line`.
- Differential unit test for the hash table against a reference model.
- Full stack traces for leaks and invalid frees.
- Reachability scan at exit (globals, stacks and heap), to separate
  unreachable blocks from blocks still referenced, as Valgrind does.

## Project layout

```
include/    headers (types, formatter, hash table)
src/        dl_hook.c (hooks), table.c (hash table), fmt.c (formatter)
tests/      integration tests, run with the detector preloaded
scripts/    run_tests.sh
build/      build output (not versioned)
```
