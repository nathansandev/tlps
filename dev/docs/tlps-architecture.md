# TLPS Syntax Architecture (CST and AST)

Status: Accepted (internal syntax architecture contract; top-level stage directory layout)

## Purpose

This document is the single normative reference for the internal syntax
architecture of every TLPS implementation (Go, C, C++, Rust). The active
native plans (100, 110, 120, 130) and their runner plans (111, 121, 131)
read this document and follow it. It is an implementation detail: it is not
user documentation, it is not part of the public API, and it is not part of
the C ABI.

The language authority is `docs/tlps-language-specification.md`. This
document governs internal syntax architecture only; it never defines
language semantics.

## The pipeline

Every TLPS implementation parses through the same layered pipeline, built
from scratch in its own language:

```text
source bytes
    -> lossless lexer (raw tokens and trivia)
    -> complete, error-tolerant CST parser
    -> AST builder
    -> unresolved AST
    -> name and type resolution
    -> type inference and semantic validation
    -> immutable semantic Document
```

The semantic `Document` is the sole input to the document consumers, so
encoding and native conversion never touch the syntax trees:

```text
semantic Document
    -> canonical encoding
    -> native conversion
```

The layers give CST and AST one precise meaning each, separate source syntax
from semantics, and make future source tooling (a formatter or language
server) possible without a parser rewrite. Those tools are not part of this
decision, are not deliverables of any active plan, and no formatter, LSP,
command, or public syntax API is introduced by this document.

## Layer contracts

### Layer 1: lossless lexer

- Scans bytes with checked advancement; it never converts the whole input to
  runes before validation.
- Produces raw tokens and trivia (whitespace, line and block comments) with
  exact byte ranges.
- Retains raw lexemes: exact string escape spellings, exact number spellings
  including underscores and exponent case, exact identifier text, and line
  ending forms (LF and CRLF).
- Computes cooked string values and number classification later, during AST
  building or semantic passes; cooked values never replace raw text.
- Rejects lexical errors (invalid UTF-8, BOM, NUL, malformed escapes) with
  positions, while remaining representable in the token stream for
  error-tolerant parsing.

### Layer 2: complete CST

- The CST is a complete, lossless representation of the source. Concatenating
  the raw text of its leaf tokens and trivia in order reproduces the input
  byte-for-byte, including malformed source.
- Ordered node and token ranges partition the source without gaps or overlaps
  using half-open byte ranges.
- Every source byte appears exactly once in the tree.
- Trivia, punctuation, delimiters, optional semicolons, trailing commas, and
  raw literal text are retained as syntax elements.
- A missing expected token is represented by a zero-width synthetic token.
- Unexpected input is retained under explicit error nodes and is never
  silently discarded.
- Recovery always consumes input or terminates at a known synchronization
  point; it never loops without progress.
- Invalid UTF-8, BOMs, and NUL bytes remain representable in the CST even
  though the semantic layers reject them.
- CST nodes are arena or storage allocated, bounded by the existing input and
  token limits, and no separate syntax-node limit class is introduced by this
  decision.

### Layer 3: AST builder and unresolved AST

- The AST builder converts the CST into an unresolved syntax AST. It drops
  trivia and punctuation, computes cooked string values, and retains
  meaningful source spans.
- The AST represents every grammar production: declarations (const, struct,
  type, enum, default), type expressions, values (scalars, arrays, anonymous
  objects, struct instantiation including strict `Name{}` and forced
  `Name!{}` forms), entries, and references by spelling.
- The AST is unresolved. It performs no name resolution, no schema lookup, no
  struct-default application, no type inference, no union branch selection,
  and no native conversion. `Name{}` is a struct-instantiation node even when
  `Name` is undeclared; the resolver reports the unknown name later.
- Malformed but recoverable declarations remain representable in the AST with
  their error provenance so downstream layers never see an invalid construct
  as valid.

### Layers 4 and 5: resolution, inference, validation, semantic Document

- Resolution enforces the shared namespace, declaration order, backward-only
  references, guarded recursion, and the final-default rules from the
  specification.
- Inference and validation produce resolved and inferred types, applied
  defaults, optional absence versus explicit null, struct/enum/union identity,
  forced extras, and validated exact numbers.
- The published semantic `Document` (and its schema, declaration, type, and
  value views) remains the only public model in every implementation.
  Internal semantic value records describe values, not parse trees, and a
  published document never retains syntax nodes.

## CST retention and visibility

- Ordinary parsing discards the CST and AST after the semantic document is
  built. A published `Document` does not retain syntax trees, so regular
  decoding does not permanently pay for three representations.
- CST and AST types are not part of any supported public API contract. In Go
  the stage packages are importable like the existing `go/lexer` precedent,
  but only the root `tlps` package is the supported public surface;
  in C and C++ they never appear in `include/tlps/` headers; in Rust they are
  private modules not re-exported by `lib.rs`. CST and AST structures are never
  part of the stable C ABI and are not observable through shared fixtures.
- A future syntax-parsing operation that returns or retains a CST requires
  its own approved plan; this document defines the internal contract such a
  plan would build on.

## Naming and organization per language

Each implementation follows its own standard style. The conceptual layer names
are shared; the code is not.

| Language | Style authority | Layout |
|---|---|---|
| Go | Go standard (gofmt, effective Go) | Stage packages at `go/` top level: `go/lexer` (`Scanner`, `Token`, `Kind`, `Position`, `Span`, source scanning), `go/parser` (`Tree`, `Node`, `NodeKind` CST types, error-tolerant `Parser` with recovery), `go/ast` (`Document`, `Declaration`, `TypeExpr`, `Value`, `Builder` unresolved AST types), `go/resolver` (`Resolve` plus resolver-owned result and DTO types); root package `tlps` is the main API and semantic model and keeps the semantic value record unexported |
| C | DStyle-C (`/part/repos/vx/dstyle/DStyle-C.md`; C17, Allman, PascalCase, `Module_Function`) | Stage directories at `c/` top level: `c/lexer/` (`Source_*`, `Lexer_*`, `Token_*`), `c/parser/` (`Cst_*`, `Parser_*`, `Recovery_*`), `c/ast/` (`Ast_*`, `AstBuilder_*`), `c/resolver/` (`Resolve_*`, `Infer_*`, `Validate_*`); top-level model files (`document.c`, `value.c`, `schema.c`, `number.c`, `encode.c`, `convert.c`, `diagnostic.c`, `limits.c`, `abi.c`, `version.c`, `internal.h`, `allocator.c`, `arena.c`) implement the public ABI in `c/include/tlps/` |
| C++ | DStyle-Cpp (`/part/repos/vx/dstyle/DStyle-Cpp.md`; C++20, namespace `tlps`, PascalCase, `m_`/`s_`/`k_`) | Stage directories at `cpp/` top level: `cpp/lexer/` (`Lexer`, `Token`, `Source`), `cpp/parser/` (`Cst`, `Parser`, `Recovery`), `cpp/ast/` (`Ast`, `AstBuilder`), `cpp/resolver/` (`Resolver`, `Validator`); top-level model files (`storage.*`, `builder.*`, `schema.*`, `number.*`, `document.*`, `value.*`, `encode.*`, `diagnostic.*`, `limits.*`) implement the public headers in `cpp/include/tlps/` |
| Rust | Rust standard (rustfmt defaults, snake_case, `#![forbid(unsafe_code)]`) | Stage modules at `rust/src/` top level: `rust/src/lexer/` (`source.rs`, `lexer.rs`, `token.rs`), `rust/src/parser/` (`cst.rs`, `parser.rs`), `rust/src/ast/` (`ast.rs`, `builder.rs`), `rust/src/resolver/` (`resolve.rs`, `validate.rs`); top-level modules (`lib.rs` main API, `types.rs`, `document.rs`, `value.rs`, `number.rs`, `encode.rs`, `writer.rs`, `convert.rs`, `error.rs`, `span.rs`, `limits.rs`) |

Rules:

- Stage directory names are identical across languages (`lexer`, `parser`, `ast`, `resolver`) so
  porting is a mechanical path translation: `go/parser/cst.go` maps to
  `c/parser/cst.c`, `cpp/parser/cst.cpp`, and `rust/src/parser/cst.rs`.
- The CST lives in the `parser` stage as the parser's output; the token model
  lives in the `lexer` stage.
- Go has no `internal/` directory: the pipeline packages (`go/lexer`,
  `go/parser`, `go/ast`, `go/resolver`) are importable, matching the existing
  public `go/lexer` precedent. The root `tlps` package remains the only
  supported public API surface. Token kinds and source positions fold into
  `go/lexer`.
- No implementation copies another implementation's stage source, generated
  tables, or node layouts. Only the shared specification, fixtures, and this
  document are shared inputs.
- Exact file layout inside each stage is owned by its implementation plan
  (110, 120, 130), constrained by this table. The Go layout follows the
  completed plan 071.

## Current implementation status

- Go: implemented. Public parsing routes through the layered pipeline in
  the root `tlps` package (`resolvePipeline`): `go/lexer` (lossless
  scanner), `go/parser` (error-tolerant CST), `go/ast` (unresolved AST
  builder), and `go/resolver` (semantic resolution), publishing the
  immutable `Document`. The former `go/token` package is removed; token
  kinds, spans, and source positions live in `go/lexer`.
- C: `c/` contains build scaffolding only (`CMakeLists.txt`,
  `README.md`). The public ABI headers (plan 100) and the stage layout
  (plan 110) are pending.
- C++: `cpp/` contains build scaffolding only (`CMakeLists.txt`,
  `README.md`). The stage layout is the target of plan 120.
- Rust: no crate is present. The stage layout is the target of plan 130.

The completed Go plans (071 through 076) satisfied their adoption rows and
are archived under `dev/archive/plans/`.

## Consumer requirements

| Consumer | Adoption required |
|---|---|
| Plan 100 (C ABI) | CST and AST structures are private C implementation details and never part of the ABI surface. |
| Plans 110, 120, 130 (C, C++, Rust) | Implement the complete pipeline from scratch in their own language and style; add byte-exact CST reconstruction and unresolved-AST tests. |
| Plans 111, 121, 131 (native runners) | When harnesses drive internal syntax entry points, assert byte-exact CST reconstruction and bounded recovery during replay. |
| Plan 160 (release verification) | Consume carried syntax-layer invariant evidence from each implementation; verify independence of syntax-layer code. |

Invariants carried from the completed Go work bind every implementation:
encoding operates on the semantic document model only and the CST is never
an encoding input; lexical and syntax diagnostics originate from the
lossless lexer and CST parser; transient syntax-tree construction is
bounded by the existing input and token limits; and no published document
retains syntax memory.

## Verification

This is a document. Its verification is review against the language
specification and the affected active plans; no code execution is owned here.
Implementing plans verify the invariants through their own tests:

- byte-exact CST reconstruction for valid and malformed inputs;
- bounded recovery that always progresses or terminates;
- unresolved-AST fidelity (unknown names reach the resolver);
- no syntax-tree retention by a published semantic document;
- independence of syntax-layer source across implementations.

Last reviewed: 2026-09-22
