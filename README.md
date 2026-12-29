# common-lib

Common utility library for personal project.

> **Note:** Windows support is currently unstable. Linux is the recommended platform.

## Requirements

- CMake 3.16 or later
- C++17-compatible compiler (GCC, Clang, MSVC)
- Linux (recommended) or Windows

## Features

- **Core** — Logging, error codes, exceptions, factory, observer, singleton patterns
- **Threading** — Thread wrapper, task executor, timer
- **Container** — Work queues including lock-free and size-bounded variants
- **Communication** — Event system, message passing, socket and UART serial communication
- **Async** — Asio-based asynchronous TCP/UDP, event broker and transport
- **Lifecycle** — Application and resource lifecycle management
- **Math extension** — Angles, matrices and filters, built as the separate `common-math-lib` target (`common::math`)

## Third-party Libraries

- [Asio](https://think-async.com/Asio/) — Asynchronous I/O
- [GoogleTest](https://github.com/google/googletest) — Unit testing
- [FlatBuffers](https://google.github.io/flatbuffers/) — Serialization

## Build

```bash
git submodule update --init --recursive
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The project builds as C++17. Public headers are self-contained:
each header under `common/include` (and `extension/math/include`)
compiles on its own with a C++17 compiler, without requiring
build-system macro definitions.

### Build Options

| Option | Default | Description |
|---|---|---|
| `COMMON_LIB_BUILD_TESTING` | `ON` | Build unit tests |
| `COMMON_LIB_BUILD_MATH` | `ON` | Build the math extension (`common-math-lib`) |
| `COMMON_LIB_STRICT_MODE` | `ON` | Enable strict compiler warnings |
| `EVENT_THREADS` | `4` | Number of threads used by EventBus |
| `ENABLE_COVERAGE` | `OFF` | Enable code coverage reporting |

Example:
```bash
cmake -B build -DCOMMON_LIB_BUILD_TESTING=OFF
cmake --build build
```

## Test

```bash
cmake --build build
cd build && ctest --output-on-failure
```

## Code Coverage

```bash
cmake -B build -DENABLE_COVERAGE=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build --target coverage
```

Results are available at `build/coverage/html/index.html`.

CI compares line and function coverage with `.github/coverage-baseline.txt`
(job `coverage-ratchet-linux-amd64-job`) and fails on a drop of 1.0 percentage
point or more. Branch coverage is reported but not gated. To update the baseline,
copy the covered/total counts from `summary.txt` in the `coverage-data` artifact
of a CI run on the development base, and change the file through a PR.

## License

See [LICENSE](LICENSE) for details.
