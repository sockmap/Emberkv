<p align="center"><img src="assets/logo.svg" alt="Emberkv" width="520"></p>

Emberkv is an embeddable key-value store in C17. It keeps your data in an append-only log, checks every byte it reads back, and recovers on its own after a crash. It has no third-party dependencies: it uses the C runtime, the Windows API and `bcrypt.dll`, which ships with Windows.

- **Atomic writes.** A put, a delete or a batch is one checksummed frame. After a crash you get all of it or none of it.
- **Honest recovery.** A half-written tail is cut off. Damage to an earlier write is reported, never silently dropped.
- **Crash-safe compaction.** One atomic manifest replacement switches from the old files to the new ones.
- **Ordered iteration**, with an optional key prefix.
- **One writer or many readers**, enforced by a file lock. A handle can be shared between threads.
- **A command line tool** for looking inside a store, verifying it and measuring it.

Emberkv runs on Windows x64 and is built with MSVC. The platform layer is one file, [src/platform_win32.c](src/platform_win32.c), but no other platform has been written or tested, and CMake stops with an error elsewhere.

## Build

You need CMake 3.21 or later and the Visual Studio 2022 C++ build tools.

```
cmake --preset release
cmake --build --preset release
```

The tool is then at `build/bin/Release/emberkv.exe` and the library at `build/Release/emberkv.lib`. Everything compiles with `/W4 /WX`.

## Command line

```
> emberkv put demo user:1 "Ada Lovelace" user:2 Grace
> emberkv get demo user:1
Ada Lovelace
> emberkv scan demo --prefix user:
user:1  Ada Lovelace
user:2  Grace
> emberkv stats demo
stats demo
  keys           2
  segments       1
  on disk        149 B
  live           61 B
  live share     ############.................. 40.9%
  next sequence  3
  last close     clean
```

| Command | What it does |
| --- | --- |
| `get <store> <key>` | Print one value, byte for byte |
| `put <store> <key> <value>...` | Store one or more pairs atomically. `--file` and `--stdin` read a single value |
| `del <store> <key>` | Delete one key |
| `scan <store>` | List entries in key order. `--prefix`, `--limit`, `--keys-only` |
| `stats <store>` | Size, live share and recovery state. `--json` |
| `verify <store>` | Check every checksum without changing anything. `--json` |
| `compact <store>` | Rewrite live entries and drop the rest |
| `repair <store>` | Cut a damaged log back to its last good write. Needs `--discard-after-damage` |
| `bench <new-store>` | Measure this machine with a temporary store |

Exit codes: 0 ok, 1 not found, 2 usage, 3 corrupt, 4 locked, 5 other failure. Colour is used only on a terminal and respects `NO_COLOR`.

## Library

```c
#include <emberkv/emberkv.h>

ember_db *db;
if (ember_open("my-store", NULL, &db) == EMBER_OK) {
    ember_put(db, "name", 4, "Ada", 3);

    void *value;
    size_t size;
    if (ember_get(db, "name", 4, &value, &size) == EMBER_OK) {
        ember_free(value);
    }
    ember_close(db);
}
```

[include/emberkv/emberkv.h](include/emberkv/emberkv.h) is the whole API. [examples/quickstart](examples/quickstart) is a complete program with error handling, batches and iteration. To build it against an installed copy, from a Command Prompt:

```
cmake --install build --config Release --prefix install
cmake -S examples/quickstart -B build-quickstart -A x64 -DCMAKE_PREFIX_PATH="%CD%/install"
cmake --build build-quickstart --config Release
```

For a DLL, configure with `-DBUILD_SHARED_LIBS=ON -DEMBERKV_BUILD_TESTS=OFF`.

A few rules:

- Keys are 1 to 65,535 bytes, values up to 256 MiB, batches up to 1 GiB.
- An iterator fixes its set of keys when it is created and reads each value when it gets there. Keys deleted in between are skipped. Destroy iterators before closing the store.
- If a flush fails, or a failed write cannot be undone, the handle stops accepting writes and returns `EMBER_FAILED`. Reads still work. Close and reopen. The write that failed may or may not be there; every write that returned `EMBER_OK` is.

## What "durable" means here

| Sync mode | After `EMBER_OK`, the write survives |
| --- | --- |
| `EMBER_SYNC_ALWAYS` (default) | The process being killed, and a power cut if the drive honours flush requests |
| `EMBER_SYNC_NONE` | The process being killed. A power cut can lose anything written since the last `ember_sync` or `ember_close` |

Killing the process is tested for real. Power loss is **simulated** by the test suite, by dropping or zeroing everything that was not flushed. Nobody has pulled a plug.

The file format and the recovery rules are in [docs/format.md](docs/format.md).

## Tests

```
ctest --preset release
```

The suite takes about two minutes. It includes:

- **Model test.** Random puts, deletes, batches, compactions and reopens, compared with a reference map.
- **Truncation.** A 3.5 KB log cut at each of its 3,553 possible lengths. Every write that was complete at that length is recovered and the store accepts new ones. Cutting into the 40-byte file header is reported as corruption.
- **Bit flips.** Each of the 14,208 bits of a small closed log flipped in turn. All flips in data are detected.
- **Failing I/O.** A workload with 242 file operations, stopped at each one in turn, with unflushed data kept, dropped or zeroed. Then the same with a single failure at each one.
- **Killed writer.** 40 times, the test starts itself as a writer process, terminates it mid-write, and checks that every acknowledged write survived and that no partial write is visible. Half the rounds write in 2 KB pieces so that torn frames really occur, and the test fails if none did.
- **Command line.** Outputs, exit codes and bad input.

The same suite under AddressSanitizer, and the MSVC static analyser on the library and tool:

```
cmake --preset asan
cmake --build --preset asan
ctest --preset asan

cmake --preset analyze
cmake --build --preset analyze
```

## Benchmarks

Intel Core i9-12900K, 64 GB RAM, Samsung 990 PRO 2 TB (NVMe, NTFS), Windows 11, MSVC 14.44 Release build. One thread, 16-byte keys, 100-byte values. Each column is the median of three runs, chosen by put rate. Other programs were running on the machine, so expect some noise.

| Records per second | `--sync always`, 3,000 records | `--sync none`, 200,000 records |
| --- | ---: | ---: |
| put | 624 | 332,136 |
| put, batches of 100 | 66,252 | 1,804,331 |
| get, random | 462,178 | 262,668 |
| ordered scan | 507,546 | 569,949 |
| compact | 181,837 | 578,605 |
| reopen after compaction | 444,992 | 5,150,829 |

With `always`, each put waits for the drive to flush, about 1.6 ms here. Batches share one flush. Reads come from the operating system's file cache, and the two columns use different store sizes, so compare within a column.

```
emberkv bench bench-store --count 3000
emberkv bench bench-store --count 200000 --sync none
```

## Limits

- Every key, plus roughly 70 to 100 bytes, is kept in memory. Values stay on disk.
- Opening replays the whole log, so the time grows with its size.
- Compaction is manual, blocks other calls on the handle, rewrites everything that is live, and needs free space for it.
- Damage to the very last write of a store that was not closed cleanly looks the same as a torn write, so it is dropped rather than reported. The number of dropped bytes is in `stats` and `verify`.
- Checksums find accidental damage. They do not protect against someone editing the files on purpose.
- There is no encryption, compression, expiry or transaction beyond a batch.
- Do not put a store on a network share; that has not been tested.
