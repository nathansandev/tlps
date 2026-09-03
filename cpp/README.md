# TLPS C++ Implementation

This directory owns the independent C++ implementation. Its build is defined
by `CMakeLists.txt`. Specification fixtures are read from the
`tests/fixtures/spec/` tree, and shared fuzz inputs are read from the
`tests/fixtures/fuzz/` tree.

The implementation does not wrap or link to the C, Rust, or Go implementations.

Last reviewed: 2026-09-03
