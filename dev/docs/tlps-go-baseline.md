# TLPS Go Baseline (Plan 071)

Status: Complete. The Go baseline and layered pipeline work for plan 071 is
done; this record is the accepted handoff.
Owner plan: `dev/archive/plans/071-tlps-go-alignment.md` (archived)
Consumers: plan 072 (specification/fixture handoff), then plan 073 after the
072 queue decision.

This document freezes the observed Go public surface, test dispositions, and
the portable semantic handoff that plan 072 may consume. It is not a release
claim, not a v0.4.0 guarantee, and not language authority. Go-private layout
and Go-only output never override `docs/tlps-language-specification.md`.

---

## Completion handoff (plan 071)

Plan 071 is complete. The Go baseline and layered pipeline work described in
`dev/archive/plans/071-tlps-go-alignment.md` is accepted. Useful facts:

- The production parse path is the layered pipeline: lossless lexer
  (`go/lexer`), error-tolerant CST parser (`go/parser`), unresolved AST builder
  (`go/ast`), and semantic resolver (`go/resolver`), published through
  `resolvePipeline` in `go/resolve.go`. `go/token` is folded into `go/lexer`.
- The internal semantic value record is `valueRecord` in the root `tlps`
  package; the legacy `valueNode` name is retired.
- `Document`, schema, declaration, type, field, and value views are immutable
  and defensively published; references are deep-copied at exposure through
  the resolver's `cloneValue`.
- Reflection remains conversion-only: parsing, resolution, and validation do
  not consult the destination Go type.
- Verification passed: `go -C go test -count=1 ./...` (all packages, including
  `go/tests/spec`) and `go -C go vet ./...`.
- Historical legacy-versus-layered differential parity is unavailable: the
  single-pass decoder was removed with the layered adoption, so no independent
  legacy comparison exists. It is not a gate for this plan or its consumers.
- Downstream ownership is unchanged: plan 072 (discriminator spec/fixtures),
  then 073 (canonical encoding), 074 (diagnostics), 075 (resource limits), and
  076 (verification/hardening) consume this baseline in queue order.

---

## 1. Authority and version status (A0.1)

### Normative authority

| Role | Path | Status |
|---|---|---|
| Sole language authority | `docs/tlps-language-specification.md` | Normative grammar, semantics, diagnostics, canonical rules, limits |
| Accepted syntax architecture | `dev/docs/tlps-syntax-architecture.md` | Internal pipeline only (not public API, not C ABI) |
| Shared executable evidence | `tests/fixtures/spec/` | Evidence for the specification text, not an independent rule source |
| Queue coordinator | `dev/plans/010-tlps-specification-roadmap.md` | Tracking-only; v0.4.0 target, not a release claim |
| This baseline plan | `dev/plans/071-tlps-go-alignment.md` | Go document/schema/value and public API alignment |

### Version labels (do not convert)

| Label | Meaning | Where observed |
|---|---|---|
| **TLPS v0.3.0** | Current public contract and semantic companion label | README development contract; `go/tests/spec/runner.go` constant `semanticVersion = "v0.3.0"`; every `document` record in `*.expected.values` companions (`"version":"v0.3.0"`) |
| **TLPS v0.4.0** | Roadmap delivery target / alpha contract | Plan 010 and plan 071 only. Not a released guarantee. Must not be written into fixtures, package comments, or public metadata by this baseline |

Rules:

1. Alignment assertions cite the language specification (and, when relevant, the
   accepted syntax architecture). They do not cite Go behavior as authority.
2. A version conflict is handed to the roadmap. It blocks the affected baseline
   decision rather than being resolved from Go output.
3. This Phase 0 record does not decide whether a behavior is v0.3.0, v0.4.0, or
   incompatible. It only pins which labels the Go baseline currently uses.
4. Discriminator semantics are out of scope here. Plan 072 owns that decision.

### Spec version and fixture tree used by the Go baseline

- **Specification text:** the repository file
  `docs/tlps-language-specification.md` as present when this baseline was
  written. The document does not embed a separate version header beyond the
  repository contract; public contract labeling remains v0.3.0.
- **Fixture tree:** `tests/fixtures/spec/` with four categories discovered by
  `go/tests/spec/runner.go` (no manifest):

  | Category | Companion files | Approximate count (`.tlps` sources) |
  |---|---|---|
  | `valid/` | `.expected.values` | 15 |
  | `invalid/` | `.expected.error` | 55 |
  | `canonical/` | `.expected.values` + `.expected.output` | 6 |
  | `limits/` | `.limits` plus exactly one of `.expected.values` or `.expected.error` | 26 |

- **Semantic companion format:** tab-separated lines
  `kind\tpath\tjson-object`, kinds currently emitted by the Go runner:
  `document`, `declaration`, `schema`, `field`, `enum-member`, `value`.
- **Go module:** `github.com/nathansandev/tlps/go`, Go 1.21+, zero external
  dependencies. Implementation root: `go/` (packages `tlps`, `tlps/lexer`,
  `tlps/parser`, `tlps/ast`, `tlps/resolver`; spec runner under
  `go/tests/spec/`).

### Observed architecture (starting point, not target)

The current Go decoder is a single-pass combination of token movement, grammar
parsing, name resolution, inference, validation, default application, and
reflection conversion. The accepted target pipeline (plan 071 later phases) is:

```text
source bytes
  -> lossless lexer (go/lexer, token kinds and positions owned here)
  -> error-tolerant CST parser (go/parser)
  -> unresolved AST (go/ast)
  -> resolution / validation (go/resolver)
  -> immutable Document (root tlps package)
  -> Schema / Declaration / Type / FieldSchema / Value views
  -> optional reflection or custom conversion
```

Syntax trees are transient and are never part of the supported public API.
Stage packages may remain importable (lexer/token precedent) without creating a
new public syntax contract.

---

## 2. Public API inventory (A0.2)

Inventory covers every exported identifier in production sources under `go/`
excluding `*_test.go`, `go/fuzz/`, and `go/tests/`. Counts are approximate
totals of exported names (types, funcs, methods, consts, vars).

| Package / area | Approx. exported symbols |
|---|---|
| Root `tlps` (all production `.go` files) | ~297 |
| `tlps/lexer` | 5 |
| `tlps/token` | 31 |
| **Total** | **~333** |

Notable retained entry points (plan 071 required baseline surface): `Parse*`,
`Unmarshal*`, `Marshal*`, `Document` views and decode helpers, `Builder`,
streaming `Decoder`/`Encoder`, `Limits`/`DefaultLimits`, `Number`, schema/value
types, diagnostic codes and sentinel errors.

### 2.1 `go/document.go` (Document and parse entry points)

| Symbol | Signature / kind | Semantics |
|---|---|---|
| `Document` | `type Document struct` (unexported fields) | Parsed document root. Every top-level `const` is a named root child. Optional `default` selects DecodeDefault only; it never hides or replaces root values. |
| `Parse` | `func Parse(data []byte) (*Document, error)` | Parse complete document with `DefaultLimits()`. |
| `ParseWithLimits` | `func ParseWithLimits(data []byte, limits Limits) (*Document, error)` | Parse with explicit resource limits. |
| `ParseFile` | `func ParseFile(path string) (*Document, error)` | Read path and parse with default limits. |
| `ParseFileWithLimits` | `func ParseFileWithLimits(path string, limits Limits) (*Document, error)` | Read without allocating beyond input limit, then parse. |
| `(*Document).Declarations` | `() []*Declaration` | Immutable top-level records in source order (defensive copy). |
| `(*Document).Schema` | `() *Schema` | Retained immutable schema catalog. |
| `(*Document).Value` | `(name string) *Value` | Immutable view of one named top-level constant, or nil. |
| `(*Document).Root` | `() *Value` | Implicit data root object of all top-level consts (no schema decls). |
| `(*Document).Equal` | `(other *Document) bool` | Typed semantic equality of ordered declarations, constants, and default selector. Spans/formatting are not value semantics; retained schema data is compared. |
| `(*Document).Names` | `() []string` | Top-level const names in source order. |
| `(*Document).Source` | `() string` | Copy of original source text when parsed from text. |
| `(*Document).Has` | `(name string) bool` | Whether `name` is a top-level const. |
| `(*Document).DefaultName` | `() (string, bool)` | Optional default selector name. |
| `(*Document).Decode` | `(v any) error` | Decode complete implicit root into Go destination (struct or `map[string]...`). |
| `(*Document).DecodeNamed` | `(name string, v any) error` | Decode one named root child. |
| `(*Document).DecodeDefault` | `(v any) error` | Decode selected default root child. |

### 2.2 `go/marshal.go` (encode/decode convenience, builder, streams)

| Symbol | Signature / kind | Semantics |
|---|---|---|
| `Unmarshal` | `func Unmarshal(data []byte, v any) error` | Parse and decode entire root into `v` (encoding/json-shaped entry). |
| `UnmarshalNamed` | `func UnmarshalNamed(data []byte, name string, v any) error` | Parse and decode one named root value. |
| `UnmarshalDefault` | `func UnmarshalDefault(data []byte, v any) error` | Parse and decode selected default value. |
| `Marshal` | `func Marshal(v any) ([]byte, error)` | Encode Go value as TLPS bytes (value-oriented; schema decls not invented). |
| `MarshalWithLimits` | `func MarshalWithLimits(v any, limits Limits) ([]byte, error)` | Marshal with explicit limits. |
| `MarshalIndent` | `func MarshalIndent(v any, prefix, indent string) ([]byte, error)` | Deterministic encoding; prefix/indent accepted for json-compatible call sites. |
| `MarshalIndentWithLimits` | `func MarshalIndentWithLimits(v any, prefix, indent string, limits Limits) ([]byte, error)` | Indent marshal with limits. |
| `(*Document).Marshal` | `() ([]byte, error)` | Canonical encoding of the complete parsed document (API retained; format owned by plan 073). |
| `(*Document).MarshalIndent` | `(prefix, indent string) ([]byte, error)` | Document marshal with indent options. |
| `(*Document).MarshalWithLimits` | `(limits Limits) ([]byte, error)` | Document marshal with output/traversal limits. |
| `Builder` | `type Builder struct` | Constructs a multi-const document programmatically. |
| `NewBuilder` | `func NewBuilder() *Builder` | Empty builder with default limits. |
| `NewBuilderWithLimits` | `func NewBuilderWithLimits(limits Limits) *Builder` | Empty builder with explicit limits. |
| `(*Builder).SetLimits` | `(limits Limits)` | Change limits used at Build. |
| `(*Builder).Const` | `(name string, v any) error` | Add named top-level constant from Go value. |
| `(*Builder).Default` | `(name string) error` | Select existing constant for DecodeDefault. |
| `(*Builder).Build` | `() (*Document, error)` | Publish immutable Document (same model as Parse). |
| `Decoder` | `type Decoder struct` | Streaming reader of TLPS documents. |
| `NewDecoder` | `func NewDecoder(r io.Reader) *Decoder` | Decoder over `r`. |
| `(*Decoder).SetLimits` | `(limits Limits)` | Configure parse/decode limits. |
| `(*Decoder).Decode` | `(v any) error` | Parse next document and decode root into `v`. |
| `(*Decoder).Parse` | `() (*Document, error)` | Parse next document without destination conversion. |
| `(*Decoder).DecodeNamed` | `(name string, v any) error` | Parse and decode named value. |
| `(*Decoder).DecodeDefault` | `(v any) error` | Parse and decode default value. |
| `Encoder` | `type Encoder struct` | Streaming writer of TLPS encodings. |
| `NewEncoder` | `func NewEncoder(w io.Writer) *Encoder` | Encoder over `w`. |
| `(*Encoder).SetLimits` | `(limits Limits)` | Output/traversal limits. |
| `(*Encoder).SetIndent` | `(prefix, indent string)` | json-compatible indent options. |
| `(*Encoder).Encode` | `(v any) error` | Encode Go value. |
| `(*Encoder).EncodeDocument` | `(doc *Document) error` | Encode complete parsed document. |
| `InvalidUnmarshalError` | `type InvalidUnmarshalError struct { Type reflect.Type }` | Non-pointer or nil destination to Unmarshal/Decode. |
| `(*InvalidUnmarshalError).Error` | `() string` | Human-readable invalid-unmarshal message. |
| `InvalidMarshalError` | `type InvalidMarshalError struct { Type reflect.Type }` | Invalid type passed to Marshal. |
| `(*InvalidMarshalError).Error` | `() string` | Human-readable invalid-marshal message. |

Host conversion notes (not language rules): `tlps` struct tags, lower-camel
generated names, anonymous field structural mapping, unknown/unexported field
behavior, and null-to-pointer rules live in decoder/marshal reflection paths.
They must not become schema validity or type identity.

### 2.3 `go/schema.go` (declarations, schema, values)

| Symbol | Signature / kind | Semantics |
|---|---|---|
| `DeclarationKind` | `type DeclarationKind string` | Top-level declaration kind. |
| `DeclarationConst` | const `"const"` | Constant declaration. |
| `DeclarationStruct` | const `"struct"` | Struct definition. |
| `DeclarationType` | const `"type"` | Type alias or union type declaration. |
| `DeclarationEnum` | const `"enum"` | Enum declaration. |
| `DeclarationDefault` | const `"default"` | Final default selector. |
| `SourceSpan` | `struct { Start, End lexer.Position }` | Half-open source range (End immediately after range). |
| `Declaration` | `type Declaration struct` (unexported fields) | Immutable top-level declaration record. |
| `(*Declaration).Kind` | `() DeclarationKind` | Declaration kind. |
| `(*Declaration).Name` | `() string` | Declared name (default target name for default kind). |
| `(*Declaration).Index` | `() int` | Zero-based source order index. |
| `(*Declaration).Span` | `() SourceSpan` | Source span of the declaration. |
| `(*Declaration).Dependencies` | `() []string` | Backward reference dependency names. |
| `(*Declaration).DeclaredType` | `() *Type` | Explicit type annotation when present. |
| `(*Declaration).InferredType` | `() *Type` | Inferred type description. |
| `(*Declaration).ResolvedType` | `() *Type` | Const value type or inferred type. |
| `(*Declaration).Value` | `() *Value` | Const value view (reference-site metadata when applicable). |
| `(*Declaration).Struct` | `() *StructSchema` | Struct schema when kind is struct. |
| `(*Declaration).Alias` | `() *Type` | Alias target type when applicable. |
| `(*Declaration).Type` | `() *Type` | Named type for type/struct/enum declarations. |
| `(*Declaration).Enum` | `() *EnumSchema` | Enum schema when kind is enum. |
| `(*Declaration).Union` | `() *UnionSchema` | Union view when inferred type is union. |
| `Schema` | `type Schema struct` | Immutable catalog of declarations and named types. |
| `(*Schema).Declarations` | `() []*Declaration` | All declarations in order. |
| `(*Schema).Lookup` | `(name string) *Type` | Named type or builtin by spelling. |
| `(*Schema).Declaration` | `(name string) *Declaration` | First declaration with name. |
| `(*Schema).Types` | `() []*Type` | Builtins plus declared named types in declaration order. |
| `StructSchema` | wrapper over internal struct definition | Read-only struct definition view. |
| `(*StructSchema).Name` | `() string` | Struct type name. |
| `(*StructSchema).Fields` | `() []*FieldSchema` | Fields in declaration order. |
| `FieldSchema` | wrapper over internal field definition | Read-only field view. |
| `(*FieldSchema).Name` | `() string` | Field name. |
| `(*FieldSchema).Type` | `() *Type` | Field type. |
| `(*FieldSchema).Required` | `() bool` | Required field flag. |
| `(*FieldSchema).Optional` | `() bool` | Optional (including effective optional type). |
| `(*FieldSchema).HasDefault` | `() bool` | Whether a default value exists. |
| `(*FieldSchema).Default` | `() *Value` | Default value view when present. |
| `EnumSchema` | wrapper | Read-only enum definition. |
| `(*EnumSchema).Name` | `() string` | Enum name. |
| `(*EnumSchema).UnderlyingType` | `() *Type` | Primitive underlying type. |
| `(*EnumSchema).Members` | `() []EnumMember` | Members in order. |
| `EnumMember` | wrapper | One enum member. |
| `EnumMember.Name` | `() string` | Member name. |
| `EnumMember.Value` | `() *Value` | Member literal value. |
| `UnionSchema` | wrapper over `*Type` | Read-only union description. |
| `(*UnionSchema).Type` | `() *Type` | Underlying union type. |
| `(*UnionSchema).Name` | `() string` | Named union name when present. |
| `(*UnionSchema).Branches` | `() []*Type` | Branch types in order. |
| `(*UnionSchema).BranchNames` | `() []string` | Stable branch names. |
| `(*UnionSchema).RequiresDiscriminator` | `() bool` | Whether object values need discriminator metadata (observed API; semantics owned by plan 072). |
| `(*UnionSchema).DiscriminatorKey` | `() string` | Discriminator metadata key when applicable. |
| `ValueCategory` | `type ValueCategory string` | Basic value category. |
| `CategoryNull` / `CategoryBool` / `CategoryString` / `CategoryNumber` / `CategoryArray` / `CategoryObject` | consts | Category spellings. |
| `Value` | `type Value struct` (wraps unexported `*valueRecord`) | Immutable typed value view. |
| `(*Value).Category` | `() ValueCategory` | Null/bool/string/number/array/object. |
| `(*Value).Type` | `() *Type` | Resolved/inferred type. |
| `(*Value).ResolvedType` | `() *Type` | Alias for Type. |
| `(*Value).DeclaredType` | `() *Type` | Declared annotation when retained. |
| `(*Value).DynamicType` | `() *Type` | Dynamic/selected type (e.g. union branch). |
| `(*Value).Position` | `() lexer.Position` | Primary source position. |
| `(*Value).Path` | `() string` | JSON-pointer-like semantic path for diagnostics. |
| `(*Value).Span` | `() SourceSpan` | Value source span. |
| `(*Value).StringValue` | `() (string, bool)` | String payload. |
| `(*Value).NumberValue` | `() (Number, bool)` | Exact number lexeme wrapper. |
| `(*Value).BoolValue` | `() (bool, bool)` | Boolean payload. |
| `(*Value).NumberLexeme` | `() string` | Source number spelling. |
| `(*Value).Keys` / `ObjectKeys` | `() []string` | Object keys in insertion/declaration order. |
| `(*Value).Child` | `(key string) *Value` | Object child by key. |
| `(*Value).Index` | `(index int) *Value` | Array element by index. |
| `(*Value).Children` | `() []*Value` | Array children in order. |
| `(*Value).IsForced` | `() bool` | Forced struct construction (`Name!{}`). |
| `(*Value).IsExtra` | `() bool` | Extra field retained under forced construction. |
| `(*Value).IsAbsent` | `() bool` | Absent optional field placeholder. |
| `(*Value).AbsentFields` | `() []string` | Omitted optional struct fields. |
| `(*Value).IsFieldAbsent` | `(name string) bool` | Whether named field was omitted. |
| `(*Value).FieldPresent` | `(name string) bool` | Logical child presence (includes defaults when applied). |
| `(*Value).EnumName` / `EnumMember` | `() string` | Enum type and member identity when applicable. |
| `(*Value).StructName` | `() string` | Struct type name when applicable. |
| `(*Value).UnionBranch` / `UnionPath` | `() string` / `() []string` | Selected union branch metadata. |
| `(*Value).UnionDiscriminator` | `() string` | Discriminator value when retained (plan 072 owns rules). |
| `(*Value).UnionDiscriminatorPosition` | `() lexer.Position` | Discriminator site position. |
| `(*Value).Origin` | `() string` | Semantic origin label (e.g. `"const reference"`). |
| `(*Value).Reference` | `() string` | Ultimate named constant referenced, when any. |
| `(*Value).Equal` | `(other *Value) bool` | Typed semantic equality (number math equality; not lexeme identity). |

### 2.4 `go/types.go` and `go/type_parser.go`

| Symbol | Signature / kind | Semantics |
|---|---|---|
| `TypeKind` | `type TypeKind string` | Portable type kind. |
| `TypeAny` ... `TypeUnion` | 23 kind consts | Builtin, composite, alias, enum, struct, union kinds. |
| `Type` | `type Type struct` (unexported fields) | Immutable host-independent type description. |
| `BuiltinType` | `func BuiltinType(name string) *Type` | Shared builtin by spelling, or nil. |
| `(*Type).Kind` | `() TypeKind` | Kind discriminator. |
| `(*Type).Name` | `() string` | Source-level name for named types. |
| `(*Type).String` / `Canonical` | `() string` | Canonical portable type syntax. |
| `(*Type).Identity` | `() string` | Stable process-local identity (not only display text). |
| `(*Type).Arguments` | `() []*Type` | Generic arguments (array/map/tuple/optional). |
| `(*Type).Branches` | `() []*Type` | Union branches. |
| `(*Type).Underlying` | `() *Type` | Alias terminal type when available. |
| `(*Type).IsMixed` | `() bool` | Mixed any inference for array/map. |
| `(*Type).RequiresDiscriminator` | `() bool` | Discriminated-union requirement flag (observed). |
| `(*Type).DiscriminatorKey` | `() string` | Discriminator key (observed). |
| `(*Type).BranchNames` | `() []string` | Stable union branch names. |
| `(*Type).Categories` | `() []ValueCategory` | Accepted value categories. |
| `(*Type).Equal` | `(other *Type) bool` | Semantic identity equality. |
| `(*Type).IdentityChain` | `() []*Type` | Named type plus alias chain. |
| `ParseType` | `func ParseType(expression string) (*Type, error)` | Standalone portable type expression (builtins/composites only). |

### 2.5 `go/number.go`

| Symbol | Signature / kind | Semantics |
|---|---|---|
| `Number` | `type Number string` | Exact source spelling of a TLPS number. |
| `Number.String` | `() string` | Original spelling. |
| `Number.Equal` | `(other Number) bool` | Mathematical equality (ignores spelling/separators). |
| `Number.IsIntegral` | `() bool` | No fractional component. |
| `Number.Rational` | `() (*big.Rat, error)` | Exact rational value. |
| `Number.Canonical` | `() (string, error)` | Normalized canonical spelling (encoding detail; plan 073 owns document canonical bytes). |
| `Number.Int64` / `Uint64` | `() (T, error)` | Exact integer conversion without float intermediary. |
| `Number.Float64` / `Float32` | `() (T, error)` | Host IEEE conversion. |

### 2.6 `go/limits.go`

| Symbol | Signature / kind | Semantics |
|---|---|---|
| `Limits` | `struct` with Max* fields | Resource bounds for parse/decode/encode of untrusted input. Alias fields `MaxReferenceWork`, `MaxDiagnosticRecords` normalize into canonical fields. |
| `DefaultLimits` | `func DefaultLimits() Limits` | Standard safety defaults (e.g. 10 MiB input, depth 128, large node budgets). |

Limit expansion and complete budget accounting are owned by plan 075. Presence
of limit APIs here does not expand that ownership.

### 2.7 `go/errors.go` (diagnostics and sentinel errors)

| Group | Symbols | Semantics |
|---|---|---|
| Severity | `DiagnosticSeverity`, `SeverityError` | Diagnostic severity. |
| Phase | `DiagnosticPhase`, `PhaseLexical` ... `PhaseEncoding` | Pipeline phase that produced the diagnostic. |
| Codes | `DiagnosticCode`, `CodeInvalidUTF8` ... `CodeDiagnosticTruncated` (~50 TLPS#### codes) | Stable machine-readable identifiers. Methods: `String`, `Numeric`. |
| Records | `RelatedSpan`, `Diagnostic`, `(*Diagnostic).IsTruncation` | Structured diagnostic payload (code, severity, phase, message, spans, path, related, cause). |
| Extraction | `Diagnostics(err error) []Diagnostic`, `DiagnosticOf(err error) (Diagnostic, bool)` | Pull diagnostics from errors. |
| Error type | `DiagnosticError`, methods `Diagnostic`, `Error`, `Unwrap`, `Diagnostics` | Positional error with source context and optional cause. |
| Sentinels | `ErrDuplicateStructDefinition`, `ErrDuplicateField`, `ErrUnknownField`, `ErrUnknownStruct`, `ErrStructConstConflict`, `ErrDuplicateKey`, `ErrDuplicateDeclaration`, `ErrDuplicateEnumMember`, `ErrUnknownType`, `ErrTypeArity`, `ErrTypeDepth`, `ErrTypeMismatch`, `ErrNumericRange`, `ErrEmptyInference`, `ErrInvalidOptional`, `ErrInvalidOptionalDefault`, `ErrAmbiguousType`, `ErrMissingRequiredField`, `ErrUnguardedRecursion`, `ErrDuplicateBranch`, `ErrUnionNoMatch`, `ErrInvalidDiscriminator`, `ErrUnknownDiscriminator`, `ErrDiscriminatorMismatch` | `errors.Is` match targets for semantic failures. |

Diagnostic registry completeness, aggregation, and cross-implementation ordering
are owned by plan 074. Codes are inventoried because they are already exported.

### 2.8 Unexported production files (no additional public surface)

| File | Role |
|---|---|
| `go/decoder.go` | Internal single-pass decoder, reflection conversion, struct/map decode. |
| `go/declarations.go` | Internal declaration parsing helpers. |
| `go/type_validate.go` | Internal inference and validation. |

### 2.9 `go/lexer` (importable stage package and source-location primitive)

| Symbol | Signature | Semantics |
|---|---|---|
| `Scanner` | `type Scanner struct` | Hand-written lossless scanner with raw token text and trivia. |
| `NewScanner` | `func NewScanner(src []byte) *Scanner` | Create a scanner over source bytes. |
| `(*Scanner).Next` | `() Token` | Next raw token or trivia item, including a half-open source span. |
| `(*Scanner).All` | `() []Token` | Complete lossless stream ending with EOF. |
| `Scan` | `func Scan(src []byte) []Token` | Convenience complete scan. |
| `Position` | `struct { Line, Column, Offset int }` | Public source-location primitive retained by root records. |
| `Span` | `struct { Start, End Position }` | Half-open source range. |

The formerly separate `go/token` package was removed. Token kinds, raw token
spans, and keyword lookup now belong to `go/lexer`; `lexer.Position` is the
intentional shared source-location type used by the public root records.

---

## 3. Test classification (A0.2)

Classification keys:

| Class | Meaning |
|---|---|
| **retained alignment regression** | Must keep passing (or be updated in lockstep) as the document/schema/value/API baseline is aligned |
| **shared semantic evidence** | Exercises `tests/fixtures/spec/` portable records; primary handoff evidence for plan 072 |
| **implementation-detail coverage** | Locks current private/pipeline behavior that will change under layered syntax adoption |
| **obsolete behavior** | Expectation conflicts with accepted architecture or is superseded; keep file, record reason, do not delete |
| **missing fixture** | Behavior needed for baseline/handoff but not yet covered by shared fixtures |
| **downstream-owned** | Valid tests whose primary owner is a later plan (canonical 073, diagnostics 074, limits 075, fuzz 076) |

No test files are deleted in Phase 0.

### 3.1 Test file table

| Test file | Classification | Reason |
|---|---|---|
| `go/tests/spec/runner_test.go` | shared semantic evidence | Drives all shared fixtures under `tests/fixtures/spec/`; emits document/declaration/schema/field/value records labeled `v0.3.0`. Primary plan 072 handoff surface. |
| `go/document_test.go` | retained alignment regression | Root/default/named decode, references, builder publication, schema-only equality, struct defaults, deterministic key order. Core Document API baseline. |
| `go/declarations_test.go` | retained alignment regression | Declaration records, kinds, types, and ordering. |
| `go/schema_test.go` | retained alignment regression | Struct fields, recursive type descriptions, struct definition decode. |
| `go/type_parser_test.go` | retained alignment regression | Standalone `ParseType` portable expressions. |
| `go/type_validate_test.go` | retained alignment regression | Enum, alias, and union validation outcomes. |
| `go/number_test.go` | retained alignment regression | Exact `Number` math, separators, integral/float conversion boundaries. |
| `go/decoder_test.go` | retained alignment regression (host conversion subset) | Unmarshal of scalars, compounds, null, structs, maps, trailing commas, tags, anonymous fields, named/default decode. Language-valid cases are alignment; destination-type outcomes are host policy. |
| `go/marshal_test.go` | retained alignment regression + downstream-owned (canonical) | Round-trip and Builder/Encoder safety are baseline API. Exact byte layout and "canonical" claims are provisional until plan 073. |
| `go/errors_test.go` | retained alignment regression + downstream-owned (diagnostics) | Positional `tlps:line:col` formatting and sentinel causes used today. Full diagnostic registry/ordering owned by plan 074. |
| `go/limits_test.go` | downstream-owned (limits) + retained smoke | Documents current limit enforcement. Expansion and complete budget classes owned by plan 075. |
| `go/lexer/scanner_test.go` | retained alignment regression | Locks lossless token spans, trivia handling, UTF-8 validation, string diagnostics, and portable ASCII tokenization. |
| `go/fuzz/*_test.go` (if present) | downstream-owned (fuzz) | Corpus smoke and fuzz harnesses owned by plan 076 hardening, not Phase 0 baseline freeze. |

### 3.2 Obsolete or provisional expectations (recorded, not deleted)

| Area | Observation | Disposition |
|---|---|---|
| Lexer trivia discard | Current lexer drops whitespace/comments; STRING tokens store cooked text | Obsolete relative to accepted lossless lexer architecture. Tests remain until Phase 1 replaces them. |
| Single-pass decoder | Parse, resolve, validate, and reflect share one type | Implementation detail; not a public contract. Layered packages replace internals without requiring fixture changes for portable semantics. |
| `semanticVersion = "v0.3.0"` in runner and fixtures | Correct public contract label | Must not be silently rewritten to v0.4.0. Roadmap reconciliation owns any future label change. |
| Document/Marshal "canonical" wording | API exists and tests round-trip | Format correctness and idempotence owned by plan 073. Baseline retains API availability only. |
| Discriminator accessors and codes | Exported (`UnionDiscriminator`, `CodeDiscriminator`, related sentinels) | Observed surface only. Normative rules and fixtures owned by plan 072. |
| Reference deep-copy at exposure | Documented in plan 071 observed baseline | Retained behavior for this baseline; lazy ID model is future work, not a Phase 0 claim. |

### 3.3 Missing fixture notes (for plan 072 / later, not Phase 0 work)

Shared fixtures already cover a broad valid/invalid/canonical/limits matrix.
Gaps that are intentionally out of this contract freeze:

- Object-union discriminator normative cases (plan 072).
- Full diagnostic code/phase/span companion format (plan 074).
- Expanded limit classes beyond current companion keys (plan 075).
- Lossless trivia/CST round-trip fixtures (implementation-local after Phase 1;
  not shared language authority).

---

## 4. Baseline handoff contract for plan 072 (A0.3)

### 4.1 Purpose and non-goals

Plan 072 consumes **portable semantic records** projected from a validated
`Document`, not Go-private `valueRecord` layout, not reflection destinations, and
not Go marshal byte strings as language authority.

**In scope for this handoff:** document, declaration, schema, field, and value
views (plus enum-member summaries already emitted by the runner).

**Explicitly out of this contract** (later plans own them):

| Concern | Owner |
|---|---|
| Object-union discriminator normative rules and fixtures | plan 072 (decision), not frozen here as required fields beyond optional observed metadata |
| Canonical byte rules, normalization, ordering, idempotence | plan 073 |
| Diagnostic code registries, aggregation, recovery ordering | plan 074 |
| New/expanded resource-limit classes and full budgets | plan 075 |
| Broad fuzz corpus and hardening gates | plan 076 |

After plan 072 completes or is explicitly deferred as a whole, plan 073 consumes
this same Document/schema/value baseline for Go canonical encoding.

### 4.2 Record stream format (existing runner projection)

Each semantic companion line:

```text
<kind>\t<path>\t<json-object>
```

- Paths use JSON-pointer-like segments with `~0` / `~1` escaping.
- Empty path is allowed only for `kind=document`.
- JSON objects use portable spellings (type `String()` forms, category strings,
  exact number lexemes).
- `document.version` is the public contract label **`v0.3.0`** until roadmap
  reconciliation changes it.

Kinds and emission order (current Go runner, retained as the handoff shape):

1. One `document` record.
2. For each schema-bearing declaration (type/struct/enum): `schema` records,
   then nested `field` or `enum-member` records.
3. For each top-level declaration in source order: one `declaration` record;
   for each `const`, nested `value` records (depth-first).

### 4.3 Portable record definitions

#### Document record

| Field | Type | Required | Meaning |
|---|---|---|---|
| `version` | string | yes | Public contract label (`v0.3.0` today). Not a v0.4.0 claim. |
| `root_kind` | string | yes | Always `"object"` for the implicit root of named constants. |
| `constants` | string[] | yes | Top-level const names in **source declaration order**. |
| `default` | string or null | yes | Selected default const name, or null if absent. |

Derived from: `Document.Names()`, `Document.DefaultName()`.

#### Declaration record

Path: `/declarations/<index>`

| Field | Type | Required | Meaning |
|---|---|---|---|
| `index` | int | yes | Zero-based source order. |
| `kind` | string | yes | `const` \| `struct` \| `type` \| `enum` \| `default`. |
| `name` | string | yes | Declaration name (default target for `default`). |
| `dependencies` | string[] | yes | Backward-only referenced names (empty array if none). |
| `declared_type` | string or null | const/type/struct/enum | Explicit annotation portable spelling, or null. |
| `inferred_type` | string or null | const/type/struct/enum | Inferred portable spelling. |
| `value_path` | string | const only | Pointer to root value record (`/values/<name>`). |
| `reference` | string | optional | Ultimate const name when the const value is a reference. |

Source metadata available on the Go API (`Span`) is **not** required in the
shared semantic companion today; plan 074 may add diagnostic-oriented position
companions later. Implementations must still retain spans on public views.

#### Schema record

Path: `/types/<name>`

Common fields:

| Field | Type | Required | Meaning |
|---|---|---|---|
| `kind` | string | yes | `alias` \| `union` \| `struct` \| `enum`. |
| `name` | string | yes | Type name (document namespace). |
| `identity` | string | yes | Stable type identity string from `Type.Identity()` (nominal, not display-only). |

Kind-specific:

| Kind | Extra fields |
|---|---|
| `alias` | `underlying` (portable type string of declared target) |
| `union` | `branches` (ordered portable type strings) |
| `struct` | `fields` (ordered field name list) |
| `enum` | `underlying` (primitive type string), `members` (ordered member names) |

Discriminator requirement/key may appear on Go `Type`/`UnionSchema` accessors
but are **not** required schema-record fields in this baseline freeze.

#### Field record

Path: `/types/<struct>/fields/<field>`

| Field | Type | Required | Meaning |
|---|---|---|---|
| `name` | string | yes | Field name. |
| `type` | string | yes | Portable field type spelling. |
| `required` | bool | yes | Required flag. |
| `optional` | bool | yes | Optional (including effective optional types). |
| `has_default` | bool | yes | Whether a default exists. |
| `default` | object | when `has_default` | Value summary (category and scalar payload; see value summary). |

#### Enum-member record

Path: `/types/<enum>/members/<index>`

| Field | Type | Required | Meaning |
|---|---|---|---|
| `name` | string | yes | Member name. |
| `value` | object | yes | Value summary of the member literal. |

#### Value record

Path: `/values/<const>/...` nested by array index or object key segment.

| Field | Type | Required | Meaning |
|---|---|---|---|
| `category` | string | yes | `null` \| `bool` \| `string` \| `number` \| `array` \| `object`. |
| `type` | string or null | yes | Resolved portable type spelling. |
| `declared_type` | string | optional | When declared annotation is observable at this node. |
| `value` | string/bool | scalars | String text or bool payload. |
| `lexeme` | string | number | **Exact source number spelling** (underscores, exponent case preserved). |
| `canonical` | string | number | Normalized numeric spelling for comparison (not document canonical encoding). |
| `length` | int | array | Element count. |
| `keys` | string[] | object | Keys in retained order. |
| `mixed` | bool | array/map when typed | Mixed-any inference flag. |
| `reference` | string | optional | Referenced const name when this view is a reference. |
| `origin` | string | optional | e.g. `"const reference"` at reference sites. |
| `struct` | string | optional | Struct type name. |
| `forced` | bool | optional | Forced construction (`!{}`) when not a pure reference view. |
| `absent_fields` | string[] | optional | Omitted optional fields on struct instances. |
| `extra` | bool | optional | Extra field under forced construction. |
| `enum` / `member` | string | optional | Enum type and member identity. |
| `dynamic_type` / `union_branch` | string | optional | Selected union branch metadata. |
| `discriminator` | string | optional | Observed only; normative rules deferred to plan 072. |

Presence / default / forced state mapping:

| Semantic state | How recorded |
|---|---|
| Explicit field present | Appears as object child; `FieldPresent` true in API |
| Default applied | Child present from schema default; field record carries `has_default`/`default` |
| Optional omitted | Listed in `absent_fields` / `IsFieldAbsent` |
| Forced extras | `forced` on struct value; `extra` on extra children |
| Reference | `reference` (+ `origin` at const reference sites); nested expansion follows runner rules |

### 4.4 Source metadata (API retention, companion optional)

Public Go views retain:

- `SourceSpan` / `lexer.Position` on declarations and values
- `Value.Path()` semantic path
- Original `Document.Source()` text when parsed from bytes

Shared `*.expected.values` companions do **not** currently require span fields.
Plan 072 must not treat missing companion spans as absence of source metadata
in the implementation. Plan 074 owns diagnostic position companions.

### 4.5 What plan 072 must not treat as authority

- Go unexported `valueRecord` memory layout
- Reflection destination structs, tags, or lower-camel naming
- `Document.Marshal` / `Marshal` byte strings (plan 073)
- Lexer token `Literal` cooked strings vs raw spellings (Phase 1 changes)
- Fuzz seeds or single-implementation behavior resolving language ambiguity
- Any silent upgrade of `version` from `v0.3.0` to `v0.4.0`

### 4.6 Direct handoff note for plan 073

After the plan 072 queue decision (complete or whole-plan deferred/superseded),
plan 073 consumes:

- This baseline's Document/schema/value model and public marshal entry points
- Shared fixtures' semantic records as preconditions
- Explicit non-ownership of discriminator invention inside 073

Canonical output bytes are not defined by this Phase 0 document.

---

## 5. Intentional-change register

The following row records the intentional source-location API retarget from
the deleted token package to the surviving lexer package. It does not change
the field meanings or span convention.

| ID | Symbol / behavior | Before | After | Spec citation | Alignment test | Notes |
|---|---|---|---|---|---|---|
| A1.4-position | `SourceSpan`, `Value.Position`, `Value.UnionDiscriminatorPosition` | `token.Position` | `lexer.Position` | `go/lexer/token.go`, `go/schema.go` | `TestPublicPositionContractUsesLexerPosition` | `go/token` was removed as a duplicate lexical model; `lexer.Position` is the folded lossless source-location primitive. Compatibility impact: callers importing `go/token.Position` must retarget to `go/lexer.Position`; line, column, offset, and half-open span semantics are unchanged. |

---

## Appendix A: Fixture category inventory (reference)

Valid sources currently under `tests/fixtures/spec/valid/`:

- `aliases-unions-enums`, `comments-and-semicolon-omission`, `comments-only`,
  `declaration-order`, `empty`, `numeric-forms`, `recursive-guards`,
  `references-and-default`, `scalars-and-compounds`, `schema-only`,
  `strings-and-keys`, `struct-definitions`, `struct-instantiations`,
  `struct-presence`, `typed-collections`

Invalid, canonical, and limits trees are discovered the same way by the runner.
Counts at baseline write time: valid 15, invalid 55, canonical 6, limits 26.

## Appendix B: Package map

```text
go/
  document.go      Document, Parse*
  marshal.go       Unmarshal*/Marshal*, Builder, Decoder, Encoder
  schema.go        Declaration, Schema, Field/Enum/Union views, Value
  types.go         Type, TypeKind, BuiltinType
  type_parser.go   ParseType
  number.go        Number
  limits.go        Limits, DefaultLimits
  errors.go        Diagnostics, codes, sentinel errors
  decoder.go       (internal)
  declarations.go  (internal)
  type_validate.go (internal)
  lexer/           lossless scanner, token model, Position, and Span
  tests/spec/      shared fixture runner (semanticVersion v0.3.0)
```

Last reviewed: 2026-09-21
