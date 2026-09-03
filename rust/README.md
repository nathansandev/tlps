# TLPS Rust Implementation

This directory owns the independent Rust implementation. When `Cargo.toml`
exists, the root `Makefile` invokes Cargo here. Specification fixtures are read
from `tests/fixtures/spec/`, and shared fuzz inputs are read from
`tests/fixtures/fuzz/`.

The implementation does not call the C ABI or depend on the C, C++, or Go
implementations.

Last reviewed: 2026-09-03
