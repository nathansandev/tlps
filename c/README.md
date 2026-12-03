# TLPS C Implementation

This directory owns the independent C implementation and public C ABI. Its
build is defined by `CMakeLists.txt`. Language-conformance integration reads
the shared specification fixtures from `tests/fixtures/spec/`, and fuzz replay
uses `tests/fixtures/fuzz/`.

The implementation is not a dependency of the C++, Rust, or Go
implementations.

## Toolchain

The CMake project requires C17 and C++17 compile consumers, CMake 3.20 or
newer, and CTest. The public C and C++ header compile checks run as part of
every build.

Required preflight commands:

```text
command -v cc
command -v cmake
command -v ctest
printf 'int main(void){return 0;}\n' | cc -x c - -fsanitize=address,undefined -fno-omit-frame-pointer -o c/build/tlps-safety-probe
```

The required safety gate uses the configured compiler's AddressSanitizer and
UndefinedBehaviorSanitizer support:

```text
cmake -S c -B c/build-sanitize -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer'
cmake --build c/build-sanitize
ctest --test-dir c/build-sanitize --output-on-failure
```

All owning storage uses the allocator copied into its context. Arena storage
is immutable after construction, zero-size operations produce no owned output,
and failed construction clears output handles before releasing partial state.
Diagnostic records use stable numeric codes, bounded UTF-8 text, half-open byte
spans, bounded related locations, and a permanent truncation record when the
diagnostic budget is reached.

The supported C ABI, installed headers, negotiation, ownership, and
compatibility guarantees are described in [`../docs/c-abi.md`](../docs/c-abi.md).
The optional callback conversion API in `internal/convert.h` is not installed
and is not part of the supported ABI.

## Example

`examples/basic.c` is a standalone, runnable demo. It demonstrates parsing
named values, selecting the final default value, reading exact text and number
views, and emitting canonical bytes. Examples are user-facing programs, not
tests, and do not consume shared test fixtures.

Tests independently exercise C implementation behavior. The language-
conformance CTest entries consume the shared specification fixtures directly;
the C ABI tests remain in `tests/api/abi_test.c`. The shared fixture contract
is described in `../tests/fixtures/README.md`.

Last reviewed: 2026-10-31
