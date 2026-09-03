# C Specification Tests

The native C specification runner belongs here. It reads
`tests/fixtures/spec/valid/`, `tests/fixtures/spec/invalid/`,
`tests/fixtures/spec/canonical/`, and `tests/fixtures/spec/limits/` directly. It
must compare
stable semantic fields, diagnostics, limits, and canonical bytes without a
shared process or parser implementation.

Last reviewed: 2026-09-03
