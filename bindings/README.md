# TLPS Bindings

Future secondary-language bindings use only the supported public C ABI owned
by `c/`. See [`../docs/c-abi.md`](../docs/c-abi.md) for the C consumer contract.
They do not share parser code with any native implementation. Language
conformance is defined by the shared fixtures under `tests/fixtures/spec/`;
binding projects own their language-specific tests and conversion layers.

The shared fixture formats and maintenance rules are documented in
[`../tests/fixtures/README.md`](../tests/fixtures/README.md).

Last reviewed: 2026-09-02
