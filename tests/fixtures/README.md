# Shared Fixture Contract

The files under `tests/fixtures/` are shared inputs for independent
implementations. They describe observable language, diagnostic, limit, and
canonical-encoding behavior. The language rules remain normative in the
[TLPS Language Specification](../../docs/tlps-language-specification.md); a
fixture records a tested case and does not replace that specification.

## Fixture groups

Specification fixtures are grouped by purpose:

| Directory | Contract |
|---|---|
| `tests/fixtures/spec/valid/` | Documents that parse successfully, paired with semantic expectations. |
| `tests/fixtures/spec/invalid/` | Documents that must fail, paired with an error expectation. |
| `tests/fixtures/spec/canonical/` | Documents checked for semantic expectations and exact canonical output. |
| `tests/fixtures/spec/limits/` | Documents parsed with a companion limit configuration, then checked against either semantic expectations or an error expectation. |

Each source has the `.tlps` suffix. Its companion files use the same stem:
`.expected.values`, `.expected.error`, `.expected.output`, and `.limits`.
Internal dots in a stem are permitted. A companion without a matching source,
an unknown companion suffix, or an unexpected companion for its group is a
fixture error, not a case to omit.

The category requirements are:

- `valid`: exactly one `.expected.values` companion.
- `invalid`: exactly one `.expected.error` companion.
- `canonical`: both `.expected.values` and `.expected.output` companions.
- `limits`: one `.limits` companion and exactly one of `.expected.values` or
  `.expected.error`; `.expected.output` is not used.

The shared fuzz corpus is separate from the specification groups:

| Directory | Seed role |
|---|---|
| `tests/fixtures/fuzz/lexer/` | Lexer inputs, stored as `.tlps` files. |
| `tests/fixtures/fuzz/parser/` | Parser inputs, stored as `.tlps` files; seeds also exercise semantic validation. |
| `tests/fixtures/fuzz/marshal/` | Number inputs, stored as `.number` files. |

Fuzz harnesses are owned by the implementations, not by this shared corpus.
The native C replay harness is under `c/tests/spec/fuzz_replay.c`; the C, C++,
Rust, and Go implementation trees retain their respective native harnesses.

## Companion formats

### Semantic records: `.expected.values`

Each non-empty line contains three tab-separated columns: record kind, JSON
Pointer-style path, and a JSON object with that record's data. The document
record has an empty path, so its line has two adjacent tab characters before
the JSON object. JSON object member order is not significant; record sequence,
kind, path, array order, and values are significant.

The record kinds emitted by the Go shared specification runner are:

| Kind | Meaning and data fields |
|---|---|
| `document` | Document contract: `version`, `root_kind`, ordered `constants`, and `default` (a name or `null`). |
| `schema` | Type schema: `kind`, `name`, and `identity`; aliases also have `underlying`, unions have `branches`, and enums have `underlying` and `members`. A discriminator-required union also has `contract_version`, `discriminator_required`, `discriminator_key`, and `branch_labels`. Struct schema records have ordered `fields`. |
| `field` | Struct field: `name`, `type`, `required`, `optional`, `has_default`, and `default` when present. |
| `enum-member` | Enum member: `name` and a summarized `value`. |
| `declaration` | Ordered declaration: `index`, `kind`, `name`, `dependencies`, `declared_type`, and `inferred_type` where applicable. Const records also contain `value_path` and can contain `reference`; default records contain `name` and dependencies. |
| `value` | Value node: `category` and `type`, with category-dependent `value`, `lexeme` and `canonical`, `length`, `keys`, or `mixed`; applicable metadata includes declared type, enum/member, struct/forced/absent fields, dynamic type/union branch, reference/origin, extra, and discriminator metadata. |

The list above names the fields emitted for these record kinds, not a
free-form extension point. A field is present only in the record shapes and
conditions described here and exercised by fixtures. For example:

```text
document		{"version":"v0.3.0","root_kind":"object","constants":["name"],"default":null}
declaration	/declarations/0	{"index":0,"kind":"const","name":"name","declared_type":null,"inferred_type":"string","dependencies":[],"value_path":"/values/name"}
value	/values/name	{"category":"string","type":"string","value":"demo"}
```

Paths use `/`-separated segments. `~` in a segment is escaped as `~0`, `/` as
`~1`, and control characters below U+0020 use `\u` followed by four lowercase
hex digits. Declaration indices and array indices are decimal segments.
Object children follow the value's retained key order. Ordered arrays such as
the document's constants, schema fields, union branches, and value keys must
not be sorted by a fixture writer.

Declaration `dependencies` records dependencies resolved for that declaration.
A constant reference contributes the referenced constant's name. A default
selector contributes its target name. A type declaration contributes named
types reachable through its declared type expression, in traversal order with
duplicate names omitted. Builtin and anonymous composite types do not add
names by themselves. A struct declaration has an empty dependency list in the
current semantic records. A struct instantiation is not a constant reference:
in
`const primary = Server!{host = "edge"}`, the `primary` declaration does not
depend on a constant named `Server`; the struct's schema usage is represented
by its inferred type. By contrast, `const selected = primary` records
`dependencies:["primary"]` and `reference:"primary"`.

Semantic comparisons preserve record order and compare each record's kind and
path exactly. JSON object field order is ignored, while array order and JSON
values are compared. Number records retain their input `lexeme` and also
record the normalized `canonical` spelling, so spelling and mathematical
value are both represented. Canonical replay comparisons additionally ignore
number `lexeme` and discriminator source position because canonical text may
normalize those details; they still compare semantic and origin metadata.

### Error expectations: `.expected.error`

Each non-empty line is one `key=value` pair. `category`, `offset`, `line`, and
`column` are required. Optional fields are `code`, `severity`, `phase`,
`origin`, `end_offset`, `end_line`, `end_column`, `path`, `cause`, and
`related`. End-position fields must be supplied together. `related` is a JSON
array of related-span objects, with `offset`, `end_offset`, `line`, `column`,
`end_line`, `end_column`, and `label` fields. The Go runner rejects repeated
or unknown keys and checks the supplied diagnostic fields; category and
start position are always checked.

```text
category=forward-reference
code=TLPS4003
phase=resolution
offset=13
line=1
column=14
path=/values/copy
cause=ErrUnknownReference
```

Offsets are zero-based source byte offsets. Lines and columns are one-based;
columns follow the language's rune-based diagnostic positions. Error
expectations describe stable machine-readable behavior rather than matching a
whole human-readable error string.

### Canonical output: `.expected.output`

This file contains the complete expected canonical document bytes, including
line endings and the final newline when present. Comparison is byte-for-byte,
not a parsed or whitespace-insensitive comparison. For example, the canonical
form of a simple constant is:

```tlps
const name = "demo";
```

The actual `.expected.output` file consists of that text followed by its final
newline.

### Limits: `.limits`

Each line sets one supported limit with `max_<field>=<non-negative integer>`.
The names correspond to the implementation limits, for example:

```text
max_array_entries=1
```

For Go, aliases `max_reference_work` and `max_diagnostic_records` map to
`max_const_reference_work` and `max_diagnostics`; specifying both spellings
for one limit is ambiguous. Keep shared limit files to fields supported by all
implementations that consume the fixture.

## Ownership and execution

Fixtures are shared data; parsing, comparison, and fuzz execution belong to
each implementation's own runner and public implementation. The Go runner at
`go/tests/spec/runner.go` discovers all four specification groups and is run
with `go -C go test -race -count=1 ./...`. The C runner and fixture discovery
are under `c/tests/spec/`; run its focused fixture suite with
`make test-c-spec`. The C++ specification runner is at
`cpp/tests/spec/runner.cpp` and consumes the repository-root shared fixtures
under `tests/fixtures/spec/` directly; no C++ fixture copies are used. The Rust
directory contains `tests/spec/README.md` describing its intended native
ownership.

Discovery must fail on a missing source or required companion, unsupported
companion/file, invalid fixture layout, or an empty discovered group. The Go
runner explicitly fails if no fixtures are discovered. C fixture discovery
rejects unsupported files and empty fixture sets. Do not catch such failures
or turn them into a skipped test. The root `make test` target runs the
available implementation suites, but its Rust target is conditional on
`rust/Cargo.toml`; an absent manifest means Rust is not run by that target.

## Maintenance

When adding or changing a case:

1. Put the `.tlps` source in the group that matches the behavior under test.
2. Add exactly the required companion files for that group, with the same
   stem. Keep canonical bytes in `.expected.output` and structured outcomes in
   their corresponding companion formats.
3. If the case constrains resource limits, add `.limits` only in the `limits`
   group and provide exactly one semantic or error expectation.
4. Preserve stable names, path encoding, record order, and exact output bytes.
   Avoid asserting incidental human-readable diagnostic prose.
5. Update every implemented native runner that consumes the shared group or
   corpus. A runner failure is not grounds for skipping the fixture; resolve
   whether the implementation or expectation is wrong.

Use the fixture contract together with the normative specification when a
fixture appears to disagree with the language rules. First establish the
fixture's intended behavior from its category, source, companions, and
implementation contract. A fixture does not silently amend the specification.
If source or companion data is stale, correct the fixture and affected
expectations. If implemented behavior intentionally extends or contradicts
the specification, identify the version and scope explicitly and resolve that
contract mismatch in the normative specification and all affected
implementations before treating it as accepted behavior. Do not infer a new
language rule from one implementation's output.

Last reviewed: 2026-10-31
