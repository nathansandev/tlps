# C++ Fuzz Harnesses

The deterministic replay executable reads the shared
`tests/fixtures/fuzz/{lexer,parser,marshal}/` corpus directly. Lexer and parser
inputs are `.tlps` files; marshal inputs are `.number` files. No corpus data is
copied under `cpp/`. Every discovered input is replayed twice and must produce
the same bounded classification. Expected parse and conversion failures are
classified separately from replay failures.

The replay budget is 256 KiB each for input and canonical output, 64 levels of
value depth, 32 levels of type depth, 2,048 declarations, 16,384 tokens and
type nodes, 65,536 value and conversion nodes, 16,384 reference operations,
65,536 validation and union operations, 8,192 entries per array or map and
65,536 total entries of each kind. Individual strings and total key bytes are
limited to 64 KiB; numeric lexemes are limited to 4,096 digits and exponents
to 10,000. The source also bounds fields, schemas, diagnostics, and replay
classification to 512 KiB.

The ordinary replay target uses only the C++ standard library. Optional
compiler sanitizer, leak-tool, and LibFuzzer flag availability are reported by
CMake when configured; no external fuzz engine is required by deterministic
replay.

Last reviewed: 2026-09-25
