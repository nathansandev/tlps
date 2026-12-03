# TLPS C++ implementation

This directory contains an independent C++20 implementation of TLPS in the
`tlps` namespace. The implementation uses the C++ standard library and does not
link to or call another language implementation.

## Contract and fixture identity

The recorded language target is the TLPS v0.3.0 public baseline plus the
ratified v0.4.0 object-union discriminator addition. The canonical encoding
format is v1. The normative source is
[`docs/tlps-language-specification.md`](../docs/tlps-language-specification.md).

The shared specification fixture identity is the repository's
`tests/fixtures/spec/{valid,invalid,canonical,limits}/` tree, interpreted using
[`tests/fixtures/README.md`](../tests/fixtures/README.md). The fixture suite has
no separate version field; its identity is the checked-in tree at the
repository revision being built. Fixture data and fuzz corpus inputs are kept
under `tests/fixtures/` and are not copied into `cpp/`.

## Public headers

| Header | Public surface |
|---|---|
| `tlps/diagnostic.hpp` | `SourceSpan`, stable `ErrorCode` values, `Diagnostic`, severity names, and bounded diagnostic rendering with `RenderDiagnostic`. Spans carry byte offsets and lengths plus one-based line and column positions. Diagnostics can carry related spans and a structured path. |
| `tlps/result.hpp` | `Result<T, E>` and `Result<void, E>`, with `Success`, `Failure`, `HasValue`, and boolean testing. Non-void results provide checked `Value` and `Error` access; void results provide checked `Error` access. Accessing the inactive alternative throws `std::logic_error`; allocation failures follow normal C++ allocation behavior. |
| `tlps/number.hpp` | Exact `Number` lexeme storage, validated construction with `Number::Parse`, `Number::String` returning the retained original lexeme, `Number::Canonical` removing digit separators and normalizing exact decimal spelling (for example, `1.250e2` becomes `125`), mathematical-integrality checks, and checked signed, unsigned, and floating conversion. |
| `tlps/value.hpp` | `ValueKind` and immutable `ValueView` access to scalar values, arrays, ordered objects, spans, struct and enum identity, inferred and declared types, union metadata, references, and absent or extra fields. Indexed and typed access returns `Result`; object lookup returns `std::optional`. The lower-case `as_number` free function forwards to `ValueView::AsNumber`. |
| `tlps/schema.hpp` | `TypeKind` and owner-retaining `SchemaView` access to schema names, struct fields and defaults, aliases, enum members, union alternatives and discriminator metadata, and source spans. |
| `tlps/document.hpp` | `Limits`, `ParseOptions`, declaration metadata, `Document`, and bounded `Parse` overloads for `std::string_view` and `std::istream`. A document exposes constant names, declarations, schemas, named/default value lookup, owned source text, and canonical string output. Lower-case free-function entrypoints `parse`, `canonical`, `find_value`, and `find_schema` forward to the corresponding PascalCase API. Stream parsing buffers at most `maxInputBytes` before lexing. |
| `tlps/encode.hpp` | `WriteCanonical(const Document&, std::ostream&)`, which writes the same canonical bytes as `Document::Canonical` and reports output-stream failures as `ErrorCode::StreamError`. |
| `tlps/convert.hpp` | `ConversionOptions`, `FromValue`/`from_value`, `ToValue`/`to_value`, and customization traits. Built-in mappings cover booleans, strings, `Number`, arithmetic numbers, enums, optionals, vectors, arrays, maps, unordered maps, tuples, pairs, and variants. User-defined types use `FieldTraits`, `TupleTraits`, `EnumTraits`, `AliasTraits`, or `UnionTraits`, as appropriate. |
| `tlps/tlps.hpp` | Umbrella include for the public headers listed above. |
| `tlps/detail/budget.hpp` | Internal checked-budget and traversal helpers used by the implementation. The `detail` header is not a supported customization API. |

`Limits` configures bounds for input and output bytes, value and type depth,
declarations, tokens, nodes, strings, identifiers, keys, collections, schemas,
references, validation and union work, diagnostics, conversions, and numeric
digits and exponents. `ParseOptions` passes these bounds to `Parse`, while
`ConversionOptions` supplies the same limits to native conversions.

### Native conversion customization

`FieldTraits<T>` describes a user struct as a tuple of member descriptors.
`Name()` is optional; when omitted, the implementation generates a schema
name. A field without extra options is required, an `std::optional<T>` field
defaults to optional presence, and explicit options use `RequiredField<T>()`,
`OptionalField<T>()`, or `DefaultedField(value)`:

```cpp
#include <tlps/convert.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <tuple>

struct Service
{
    std::string host;
    int retries = 0;
    std::optional<std::string> note;
};

namespace tlps
{

template <>
struct FieldTraits<Service>
{
    static constexpr std::string_view Name() { return "Service"; }
    static constexpr auto Fields()
    {
        return std::tuple{
            MakeField("host", &Service::host),
            MakeField("retries", &Service::retries, DefaultedField(3)),
            MakeField("note", &Service::note)
        };
    }
};

}
```

`TupleTraits<T>` adapts a user type to and from a standard tuple. `EnumTraits<T>`
provides a stable schema name and a tuple of `(member-name, enum-value)` pairs;
numeric-only enums set `NumericOnly = true`. `AliasTraits<T>` names an alias and
provides `Type`, `ToUnderlying`, and `FromUnderlying`. `UnionTraits<std::variant<...>>`
provides stable branch names with `BranchName(index)`; explicit names are
recommended for object alternatives because required discriminator metadata
uses those labels. Conversion validates enum membership, required fields,
unknown fields, and variant selection, and reports errors with a structured
value path. `ToValue` constructs and validates semantic values and schemas
before canonical encoding; it does not concatenate TLPS source text.

The parser has an internal lexer, concrete-syntax parser, AST builder, and
resolver. Implemented behavior includes constants and backward references,
structs, aliases, enums, unions, a final default selector, exact numbers,
UTF-8 validation, schema validation, guarded direct struct recursion, and the
ratified `$type` discriminator for object unions. `Document`, `ValueView`, and
`SchemaView` retain immutable shared storage, so views and returned string views
remain backed by the document data after the original `Document` is moved or
destroyed. Canonical output is available as a string or through an output
stream.

The local unit and API tests independently exercise these implementation
surfaces. The API tests cover the public API boundary and document, view, and
canonical behavior; unit tests cover results, diagnostics, limits, numbers,
lexing, source handling, concrete and abstract syntax, resolution, validation,
and conversion.
The shared-spec test runner reads the shared specification fixtures directly
from the root `tests/fixtures/spec/` tree and is part of normal C++ testing.
Deterministic fuzz replay processes each discovered checked-in corpus input
twice under fixed budgets. These test targets do not claim that external
sanitizer or leak-tool runs have passed; their availability is reported during
CMake configuration.

## Examples

Each example is a standalone, runnable demo executable built by CMake. Examples
are user-facing programs, do not consume shared test fixtures, and are not used
as tests.

| Example | Demonstrates |
|---|---|
| `examples/introspection.cpp` | Parsing, declarations, defaults, schema fields, and value views. |
| `examples/exact_numbers.cpp` | Retained number lexemes, separator-free spelling, exact integer conversion, and range-sized values. |
| `examples/conversion.cpp` | User field traits, `from_value`, `to_value`, variant conversion, limits, diagnostics, and canonical output. |
| `examples/unions.cpp` | Object-union discriminator metadata and conversion to a labeled `std::variant`. |
| `examples/limits.cpp` | Parse and conversion resource limits and their error codes. |
| `examples/diagnostics.cpp` | Structured duplicate-field diagnostics, related source spans, and rendered context. |
| `examples/canonical.cpp` | Canonical formatting of declarations and values. |

## Ownership and errors

Parsing returns `Result<Document, std::vector<Diagnostic>>`; native conversion,
number conversion, canonical string generation, and stream writing return
`Result` values as declared by their headers. Parse errors retain structured
codes, spans, messages, and related locations. Conversion customizations that
throw standard exceptions are reported as `ErrorCode::ConversionFailure`,
except `std::bad_alloc`, which follows normal C++ allocation behavior.

Documents and views share immutable storage. A view owns a reference to that
storage, and any `std::string_view` obtained from it remains valid while the
view remains alive. `Document::Source()` is likewise backed by storage retained
by the document.

## Build and tests

```sh
cmake -S cpp -B cpp/build -DCMAKE_BUILD_TYPE=Release
cmake --build cpp/build
ctest --test-dir cpp/build --output-on-failure
```

CMake reports compiler identity, version, driver, warning flags, sanitizer and
LibFuzzer flag support, and whether Valgrind is available. Flag detection does
not replace running the corresponding sanitizer or leak checker.

For GCC- or Clang-compatible sanitizer flags, use a separate build tree:

```sh
cmake -S cpp -B cpp/build-sanitize -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build cpp/build-sanitize
ctest --test-dir cpp/build-sanitize --output-on-failure
```

Run a separate LeakSanitizer build only when CMake reports that its flag is
supported. On platforms where AddressSanitizer includes leak detection, inspect
that runtime result rather than combining address and leak sanitizer flags.

The fuzz replay executable consumes the shared lexer, parser, and marshal
corpus directories directly. Its self-test uses temporary local data.

Focused test selections can be run with the registered names:

```sh
ctest --test-dir cpp/build -R '^tlps_cpp_unit_limits'
ctest --test-dir cpp/build -R '^tlps_cpp_unit_resolve|^tlps_cpp_unit_validate'
ctest --test-dir cpp/build -R '^tlps_cpp_api_views|^tlps_cpp_unit_canonical'
ctest --test-dir cpp/build -R '^tlps_cpp_unit_convert|^tlps_cpp_unit_traits|^tlps_cpp_unit_to_value'
```

Last reviewed: 2026-10-31
