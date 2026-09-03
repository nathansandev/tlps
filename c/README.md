# TLPS C Implementation

This directory owns the independent C implementation and public C ABI. Its
build is defined by `CMakeLists.txt`. Specification fixtures are read from the
`tests/fixtures/spec/` tree, and shared fuzz inputs are read from the
`tests/fixtures/fuzz/` tree.

The implementation is not a dependency of the C++, Rust, or Go
implementations.

Last reviewed: 2026-09-03
