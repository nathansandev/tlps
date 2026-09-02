# TLPS Language Specification

## Status and scope

This document specifies the TLPS language implemented by this repository. It
defines source encoding, lexical tokens, grammar, declaration order, values,
types, validation, diagnostics, canonical encoding, and resource limits. TLPS
is a data format. It does not contain executable expressions, functions,
imports, or a runtime.

The grammar is normative. The semantic rules and tables in this document are
normative unless they explicitly describe a host-language API.

## Notation

The grammar uses EBNF:

- quoted text is a terminal;
- `|` separates alternatives;
- `[ ... ]` is optional;
- `{ ... }` repeats zero or more times;
- parentheses group alternatives or sequences;
- names written in lower case are nonterminals.

Whitespace and comments described in the lexical section may occur between
tokens unless a rule says that a token must be adjacent to another token.

## Lexical specification

### Source encoding and trivia

Source is valid UTF-8. A UTF-8 byte order mark at the beginning of the source
is rejected. A literal NUL character is rejected. Invalid UTF-8 is diagnosed
at the first invalid byte.

The lexer ignores spaces, horizontal tabs, carriage returns, and line feeds.
It recognizes the following comments:

| Form | Extent |
|---|---|
| `//` | From the two slash characters through, but not including, the next line feed or end of source. |
| `/*` ... `*/` | A non-nested block comment. |

An unterminated block comment is an error. A slash that does not begin one of
these comment forms is an illegal character.

### Identifiers and reserved words

Identifiers use the portable ASCII grammar:

```ebnf
identifier = identifier-start, { identifier-continue } ;
identifier-start = "A" ... "Z" | "a" ... "z" | "_" ;
identifier-continue = identifier-start | "0" ... "9" ;
```

Non-ASCII identifier characters are rejected. The following words are reserved
and are emitted as keyword or literal tokens rather than identifiers:

| Word | Token or meaning |
|---|---|
| `const` | Constant declaration |
| `struct` | Struct declaration |
| `type` | Type declaration |
| `enum` | Enum declaration |
| `default` | Final default selector |
| `true`, `false` | Boolean literals |
| `null` | Null literal and type name |

The builtin type names `any`, `bool`, `string`, `number`, `int8`, `int16`,
`int32`, `int64`, `uint8`, `uint16`, `uint32`, `uint64`, `float32`, and
`float64`, together with the constructors `array`, `map`, `tuple`, and
`optional`, cannot be used as top-level constant, struct, type, or enum names.
Other declaration names must still satisfy `identifier` and share one
document namespace.

### Punctuation and literals

The punctuation tokens are `=`, `:`, `!`, `|`, `<`, `>`, `,`, `;`, `{`, `}`,
`[`, and `]`.

String literals are UTF-8 strings delimited by double quotes:

```ebnf
string-literal = '"', { string-character | escape }, '"' ;
string-character = any valid UTF-8 scalar except '"', "\\", and U+0000 through U+001F ;
escape = "\\", ( '"' | "\\" | "/" | "b" | "f" | "n" | "r" | "t"
                  | "x", hex-digit, hex-digit
                  | "u", hex-digit, hex-digit, hex-digit, hex-digit
                  | "U", hex-digit, hex-digit, hex-digit, hex-digit,
                    hex-digit, hex-digit, hex-digit, hex-digit ) ;
hex-digit = "0" ... "9" | "A" ... "F" | "a" ... "f" ;
```

The simple escapes decode to their usual quote, backslash, slash, backspace,
form feed, line feed, carriage return, and tab characters. Numeric escapes
must denote a Unicode scalar value. Surrogates and values greater than
U+10FFFF are rejected. Unknown, truncated, or malformed escapes are rejected.

Object keys may use either an identifier token or a string literal. A keyword
such as `default` must be quoted when used as an object key. String keys may
contain characters that are not valid in identifiers.

Numbers have exact decimal lexemes:

```ebnf
number-literal = [ "-" ], digits,
                 [ ".", digits ],
                 [ ( "e" | "E" ), [ "+" | "-" ], digits ] ;
digits = digit, { digit | "_", digit } ;
digit = "0" ... "9" ;
```

An underscore is permitted only between two digits in one digit sequence. A
leading plus sign, hexadecimal notation, a leading decimal point, a trailing
decimal point, and an exponent without digits are invalid.

## Grammar

The grammar below operates on the tokens produced by the lexer.

```ebnf
document = { declaration } ;

declaration = const-declaration
            | struct-declaration
            | type-declaration
            | enum-declaration
            | default-declaration ;

const-declaration = "const", identifier, [ ":", type-expression ], "=", value, [ ";" ] ;

struct-declaration = "struct", identifier, "{", [ struct-fields ], "}", [ ";" ] ;
struct-fields = struct-field, { [ ";" ], struct-field }, [ ";" ] ;
struct-field = identifier, ":", type-expression, [ "=", value ]
             | identifier, "=", value ;

type-declaration = "type", identifier, "=", type-expression, [ ";" ] ;

enum-declaration = "enum", identifier, ":", enum-backing, "{",
                   [ enum-members ], "}", [ ";" ] ;
enum-members = enum-member, { [ ";" ], enum-member }, [ ";" ] ;
enum-member = identifier, "=", ( string-literal | number-literal ) ;
enum-backing = "string" | integer-type ;
integer-type = "int8" | "int16" | "int32" | "int64"
             | "uint8" | "uint16" | "uint32" | "uint64" ;

default-declaration = "default", identifier, [ ";" ] ;

type-expression = type-primary, { "|", type-primary } ;
type-primary = type-name
             | "array", "<", type-expression, ">"
             | "map", "<", type-expression, ">"
             | "tuple", "<", type-expression, { ",", type-expression }, [ "," ], ">"
             | "optional", "<", type-expression, ">" ;
type-name = identifier | "null" ;

value = "null"
      | "true"
      | "false"
      | string-literal
      | number-literal
      | array-value
      | object-value
      | struct-value
      | identifier ;

array-value = "[", [ value, { ",", value }, [ "," ] ], "]" ;
object-value = "{", [ object-entry, { ",", object-entry }, [ "," ] ], "}" ;
object-entry = ( identifier | string-literal ), ":", value ;
struct-value = identifier, [ "!" ], "{",
               [ struct-entry, { ",", struct-entry }, [ "," ] ], "}" ;
struct-entry = ( identifier | string-literal ), "=", value ;
```

The grammar permits omitted semicolons between adjacent struct fields and
between adjacent enum members when token boundaries make the next identifier
unambiguous. A comma is not a field or enum-member separator. Commas are
required between array, object, and struct-instantiation entries, and a
single trailing comma is permitted in each of those forms.

Type constructors accept exactly one argument for `array`, `map`, and
`optional`. `tuple` accepts one or more arguments and permits a trailing comma
inside its angle brackets. Parenthesized types, nullable suffixes such as
`string?`, and constructor spellings with different capitalization are not
part of the grammar.

## Declarations and document order

The parser is single-pass.

1. A type, enum, or struct must be declared before a type expression or value
   that uses it.
2. A constant reference must name an earlier `const` declaration. A forward
   constant reference is rejected.
3. Every declaration name participates in one namespace. Duplicate
   declarations are rejected. A struct and a constant with the same name are
   reported as a struct/constant conflict.
4. `default` is optional, may occur at most once, must name an earlier
   constant, and must be the final statement. It selects a convenience decode
   target; it does not remove that constant from the root or from named-value
   lookup.

An empty document and a document containing only schema declarations are
valid. The implicit root contains every top-level constant in source order and
contains no struct, type, or enum declarations. The source order of constants
is observable through the document API and retained by canonical document
encoding.

### Struct declarations and instantiation

A struct field must have a type, a default, or both. A typed field without a
default is required. A field with a default is not required. A field whose
effective type is `optional<T>` is optional and may be omitted, but an optional
field cannot have a default. An omitted optional field is absence, not an
explicit `null` value.

An untyped default infers the field type from its value. A typed default is
validated against the declared type. Defaults are applied when a struct is
instantiated and are independently materialized for separate instantiations.

`Name{...}` is strict instantiation. Every supplied field must be declared by
the named schema. `Name!{...}` is forced instantiation. It admits unknown
fields, but it does not waive required fields, type checking, or duplicate
field rejection. Unknown forced fields retain their inferred type and are
marked as extras in the document value model. Declared fields precede extras
in the retained object order.

Both forms use `=` for field assignments, unlike anonymous object values,
which use `:`. A known struct name followed by `{` or `!` is interpreted as a
struct instantiation. An unknown name in either form is an unknown-struct
error, not an anonymous object.

Direct self-reference in a struct is permitted only when a terminating path is
present. `optional`, `array`, and `map` provide such a guard. A union provides
a guard for self-reference when it contains the `null` type. An unguarded
self-reference is rejected. The implementation is single-pass, so mutual
forward recursion is not available.

### Aliases and unions

A type declaration whose right-hand side is not a union creates a named alias
with the declared underlying type. A union right-hand side creates a named
union with distinct identity. Union branches are flattened when a union is
declared and duplicate branch identities are rejected.

For a value validated against a union, every branch is tested. Exactly one
branch must accept the value. Zero matches produce a type mismatch; more than
one match produces an ambiguous-type error. There is no branch-priority rule.

### Enums

An enum backing type is exactly `string` or one of the eight sized integer
types. The declaration may be empty. Each member has an explicit string or
number literal, and both member names and normalized member values must be
unique. A value of an enum type must match one of its explicit members.

Enum members are semantically retained with enum and member identity. A bare
literal is not an enum value unless it is validated in an enum context.

## Values and types

### Value categories

TLPS values have one of these categories:

| Category | Literal forms |
|---|---|
| Null | `null` |
| Boolean | `true`, `false` |
| String | A string literal |
| Number | A number literal |
| Array | An array value |
| Object | An object value or struct instantiation |

An identifier in value position is only a reference to an earlier constant.
Expressions, operators, calls, and arbitrary identifiers are rejected.

### Type descriptors

The builtin types are `any`, `null`, `bool`, `string`, `number`, `int8`,
`int16`, `int32`, `int64`, `uint8`, `uint16`, `uint32`, `uint64`, `float32`,
and `float64`. Composite types are `array<T>`, `map<T>`, `tuple<T...>`, and
`optional<T>`. Named aliases, structs, enums, and unions retain nominal
identity.

`optional<T>` is a field-presence type. It is valid only as the effective outer
type of a struct field, cannot contain another optional, and cannot occur
inside another composite or union type. It is not a top-level constant type.
The `null` type is separate and may be used where a value category of null is
required.

### Inference and contextual validation

Untyped scalar values infer `null`, `bool`, `string`, or `number`. A non-empty
array infers `array<T>` when all elements have the same type identity;
otherwise it infers a permanently mixed `array<any>`. A non-empty object
infers `map<T>` under the same rule for its values, or a permanently mixed
`map<any>` when the value identities differ.

Empty arrays and objects require contextual type information. An explicit
`array<T>`, `map<T>`, or compatible tuple context can validate an empty
collection. `any` is not sufficient context for an empty array or object.
Mixed inferred collections cannot later be narrowed to a concrete element
type.

When a value is validated against an explicit type, the value category, all
composite members, tuple length and positions, struct identity, enum member,
union branch, and numeric representation are checked. A type alias validates
against its underlying type while retaining alias identity.

### Exact numbers

The parsed `Number` value retains the original valid lexeme, including
separators, exponent spelling, and signed zero. Mathematical equality ignores
those spelling differences and treats equivalent zero forms as equal.

The exact value is used for integer validation. A fractional value is not an
integer. Signed and unsigned ranges are checked before assignment. Floating
conversion must produce a finite value; NaN and infinity are never valid TLPS
values. Float conversion uses the host implementation's IEEE conversion for
the requested width.

The public `Number` operations have these meanings:

| Operation | Behavior |
|---|---|
| `String` | Returns the original lexeme. |
| `Equal` | Compares exact mathematical values. |
| `IsIntegral` | Reports whether the exact value has no fractional component. |
| `Rational` | Returns a copy of the exact rational value. |
| `Canonical` | Returns a normalized finite base-10 spelling when the value has a terminating decimal representation. |
| `Int64`, `Uint64` | Require an exact in-range integer, with unsigned values non-negative. |
| `Float32`, `Float64` | Convert a valid lexeme using the requested floating-point width. |

### References and exposure

References share the immutable parsed value tree internally. Each public
materialization or typed decode receives independent mutable collection values,
so modifying one exposed reference does not modify another. Source positions
for nested keys and values are retained for later diagnostics.

## Host-language decoding API

The public Go API parses TLPS and maps values to Go destinations. `Unmarshal`
decodes the complete implicit root. `UnmarshalNamed` decodes one named
constant. `UnmarshalDefault` decodes the constant selected by `default`.
The equivalent parsed-document methods are `Decode`, `DecodeNamed`, and
`DecodeDefault`. Destinations must be non-nil pointers. Root decoding accepts
structs or maps with string keys.

Struct fields use an explicit `tlps` tag when present. Without a tag, the
generated name is the lowerCamelCase form of the exported Go field name.
Anonymous Go fields are structural nested fields, not promoted fields. An
anonymous field is therefore encoded and decoded under its generated name or
explicit tag.

When decoding to `map[string]any` or an empty interface, strings, booleans,
arrays, objects, and null retain their natural Go forms, while numbers are
`tlps.Number` values. A non-empty interface, a non-string map key type, an
unexported destination field, or an unmatched struct field is rejected.
Null assigns to pointers and empty interfaces. Assigning null to a non-pointer
destination is rejected with a diagnostic that suggests a pointer type.
Missing fields in an ordinary Go destination retain the destination's zero
value. Struct-schema required-field checking applies to TLPS struct
instantiation, not to an unrelated Go destination struct.

`Parse`, `ParseWithLimits`, `ParseFile`, and `ParseFileWithLimits` return a
retained `Document`. A document exposes its source, names, root, named values,
default name, ordered declarations, schema, and typed immutable value views.
`NewDecoder` and `NewEncoder` provide stream-oriented equivalents. A builder
can add named constants and one default selector before building a document.

## Diagnostics

### Format and positions

Positioned parse and decode errors start with `tlps: line:column: message`.
When source text is available, the error continues with a blank line, the
offending source line, and a caret. Columns and token offsets are rune-based.
The first source position is line 1, column 1. CRLF advances one line. The
first invalid UTF-8 byte is used for invalid-encoding positions.

The context shape is:

```text
tlps: 1:15: unterminated string literal

  1 | const value = "unterminated
                    ^
```

The context line is source text split at line feeds. The caret begins at the
reported column. Errors generated after parsing a retained document still use
the original nested source positions.

### Lexical and syntax messages

The following lexical messages are emitted verbatim:

| Condition | Message |
|---|---|
| Invalid UTF-8 | `invalid UTF-8` |
| Initial BOM | `UTF-8 byte order mark is not allowed` |
| NUL source character | `NUL character is not allowed in source` |
| Non-ASCII identifier character | `non-ASCII identifier character` |
| Unterminated string | `unterminated string literal` |
| Unterminated block comment | `unterminated block comment` |
| Unescaped string control | `unescaped control character in string literal` |
| Invalid string UTF-8 | `invalid UTF-8 in string literal` |
| Truncated escape | `truncated escape sequence` |
| Truncated numeric escape | `truncated numeric escape` |
| Invalid numeric escape digits | `invalid numeric escape` |
| Non-scalar numeric escape | `numeric escape is not a Unicode scalar value` |
| Unknown escape | `unknown escape sequence` |
| Invalid number | `invalid number literal "..."` |

The parser uses these exact message templates for common structural errors;
`%s` is the token name and `%q` is quoted using the host formatter:

| Condition | Message template |
|---|---|
| Wrong expected token | `expected %s, got %s` |
| Invalid top-level token | `expected const, struct, type, enum, or default declaration, got %s` |
| Invalid value start | `expected literal value, got %s (%q)` |
| Invalid object key | `expected map key, got %s` |
| Invalid struct field name | `expected field name in struct instantiation, got %s` |
| Invalid struct definition field | `expected field name in struct definition, got %s` |
| Missing struct field separator | `expected ';' or '}' after struct field, got %s` |
| Missing struct field type/default | `struct field must have a type or default` |
| Invalid enum member | `expected enum member name, got %s` |
| Enum comma separator | `enum members require semicolon terminators` |
| Invalid value identifier | `expected literal value, got IDENT ("...")` |

### Semantic messages and sentinels

The implementation exposes sentinel errors for machine matching with
`errors.Is`. Their human-readable messages are independent of the sentinel
text and are listed here:

| Sentinel | Human-readable message template |
|---|---|
| `ErrDuplicateStructDefinition` | `duplicate struct definition: 'Name'` |
| `ErrDuplicateField` | `duplicate field 'field' in struct 'Name'` |
| `ErrUnknownField` | `field 'field' not defined in struct 'Name'` or `field "field" is not defined in struct Name` |
| `ErrUnknownStruct` | `unknown struct type 'Name' (no struct definition found)` or `unknown struct type 'Name'` |
| `ErrStructConstConflict` | `struct name 'Name' conflicts with existing const` or `const name 'Name' conflicts with existing struct definition` |
| `ErrDuplicateKey` | `duplicate object key 'key'` |
| `ErrDuplicateDeclaration` | `duplicate declaration: Name` or `duplicate const declaration: Name` |
| `ErrDuplicateEnumMember` | `duplicate enum member "member"` or `duplicate enum value in "Enum"` |
| `ErrUnknownType` | `unknown type "Name"`, `type constructor "Name" is not portable`, or a builtin-shadowing message |
| `ErrTypeArity` | Constructor-specific exact-one or tuple-at-least-one message |
| `ErrTypeDepth` | `maximum type expression depth exceeded` |
| `ErrTypeMismatch` | `value of category category is not assignable to Type`, `value does not match exactly one branch of Type`, or a more specific validation message |
| `ErrNumericRange` | `number "..." is not an integer`, `number "..." is outside Type range`, or `number "..." cannot be represented as floatN` |
| `ErrEmptyInference` | `empty array requires a contextual array or tuple type` or `empty map requires a contextual map or struct type` |
| `ErrInvalidOptional` | `optional is only valid as the effective outer type of a struct field`, `optional is only valid for struct fields`, or `optional cannot contain optional` |
| `ErrInvalidOptionalDefault` | `optional field "field" cannot have a default` |
| `ErrAmbiguousType` | `value matches multiple branches of Type` |
| `ErrMissingRequiredField` | `missing required field "field" in struct Name` |
| `ErrUnguardedRecursion` | `unguarded self-reference to struct Name in field "field"` |
| `ErrDuplicateBranch` | `duplicate union branch Type in type Name` |

Other exact limit messages are listed in the limits section. A multi-error
parse result is formatted as `tlps: N errors encountered during parsing:`
followed by each error on a numbered line in discovery order. No invalid
declaration or partially validated value is published in a successful
document.

## Canonical encoding

### Parsed documents

`Document.Marshal` emits the complete retained document. It is deterministic
for a given document and has these rules:

1. Declarations are emitted in source order. Empty documents emit zero bytes.
2. Each declaration ends with `\n`. Constants use `const name`, an explicit
   declared type when one was present, ` = `, the value, and `;`.
3. Type declarations use `type Name = Type;`.
4. Struct declarations use four spaces for fields, one field per line, and
   `};` on its own line. Enum declarations use the same layout.
5. The final selector is `default name;`.
6. Comments and source formatting are not emitted.
7. Arrays and anonymous objects are emitted inline with comma-space
   separators. Object entries use `key: value`; struct entries use
   `key = value`.
8. Bare object keys are used when the key is a valid non-reserved identifier;
   all other keys are double-quoted and escaped.
9. Anonymous object and array order is retained. Struct defaults begin in
   schema order, supplied fields replace defaults in place, and supplied
   fields without a default, including forced extras, are appended in supply
   order. Omitted optional fields are not emitted.
10. A direct top-level constant reference is emitted as its reference name
    rather than expanded value. Other values retain their parsed structure.
11. Parsed number lexemes are retained. A value typed as `float32` or
    `float64` whose converted value is zero is emitted as `0`.

`Document.MarshalIndent` and `Encoder.SetIndent` can add a prefix and replace
the canonical four-space indentation. They do not change the value or
declaration semantics.

### Go-value encoding

`Marshal` emits one top-level `const` per exported field of a Go struct, in
field order. For a Go map, top-level string keys are sorted lexically. Nested
map keys are also sorted lexically. A top-level name must be a valid
non-reserved identifier. Nested keys that are not valid bare identifiers are
quoted.

Strings use the implementation's quoted UTF-8 form. Signed and unsigned
integers use exact decimal notation. Finite floats use the shortest decimal
form selected for their width and do not use non-finite values. `Number`
values are emitted using their validated original lexemes. Slices and arrays
are inline. Nested structs and maps are multiline with four-space indentation.
Nil pointers and interfaces encode as `null`; nil nested maps also encode as
`null`. A nil top-level map, cyclic pointer/map/slice graph, non-string map
key, duplicate generated key, invalid `Number`, non-finite float, or
unsupported Go kind is rejected. Shared acyclic values may be reused in
separate branches.

`Marshal` encodes values, not retained schema declarations. Use
`Document.Marshal` when type, struct, enum, union, default, or reference
declarations must be retained.

## Resource limits

`DefaultLimits` supplies these finite limits. `ParseWithLimits`, file parsing,
and stream decoding normalize every non-positive configured field back to its
default.

| Limit field | Default | Charged for |
|---|---:|---|
| `MaxInputBytes` | 10 MiB | Complete input byte length. Exactly the limit is accepted; larger input is rejected. |
| `MaxDepth` | 128 | Active parsed-value depth and later traversal depth. |
| `MaxTypeDepth` | 128 | Active type-expression depth. |
| `MaxTypeNodes` | 100,000 | Parsed type primary nodes. |
| `MaxDeclarations` | 10,000 | Every constant, struct, type, enum, and default declaration. |
| `MaxIdentifierBytes` | 1 MiB | Identifier byte length. |
| `MaxStructFields` | 1,024 | Fields in one struct definition. |
| `MaxMapEntries` | 100,000 | Entries in one parsed object or map. |
| `MaxArrayEntries` | 100,000 | Elements in one parsed array. |
| `MaxStringBytes` | 1 MiB | Decoded strings, object keys, and declaration names. |
| `MaxValueNodes` | 1,000,000 | Parsed value nodes and shared traversal work for typed decoding, materialization, and document encoding. |
| `MaxEnumMembers` | 10,000 | Members in one enum. |
| `MaxUnionBranches` | 1,024 | Branches in a union. |

The exact limit diagnostics are:

| Condition | Message |
|---|---|
| Input | `tlps: input exceeds configured limit` |
| Declarations | `declaration limit exceeded` |
| Type depth | `maximum type expression depth exceeded` |
| Type nodes | `type node limit exceeded` |
| Type union branches | `union branch limit exceeded` |
| Identifier or declaration name | `... name length exceeds configured limit` |
| Struct fields | `struct field limit exceeded` |
| Enum members | `enum member limit exceeded` |
| String | `string length exceeds configured limit` |
| Object key | `object key length exceeds configured limit` |
| Array entries | `array entry limit exceeded` |
| Object entries | `object entry limit exceeded` |
| Traversal nodes | `value node limit exceeded during typed decoding`, `value node limit exceeded during materialization`, or `value node limit exceeded during canonical encoding` |
| Traversal depth | `maximum value depth exceeded during typed decoding`, `maximum value depth exceeded during materialization`, or `maximum value depth exceeded during canonical encoding` |

Parsing and each later decode or encoding operation use their own traversal
budget. Reference expansion is charged for the expanded values, not merely
for the reference token or pointer/interface wrapper.

## Complete API example

The following program is a complete Go program. It parses schema and data
declarations, prints the root names and selected default, and prints canonical
document encoding.

```go
package main

import (
	"fmt"

	"github.com/nathansandev/tlps"
)

func main() {
	doc, err := tlps.Parse([]byte(`
type Port = uint16;
struct Server { host: string = "localhost"; port: Port = 80 }
const server = Server!{host = "edge", extra = true};
default server;
`))
	if err != nil {
		panic(err)
	}

	fmt.Println(doc.Names())
	name, _ := doc.DefaultName()
	fmt.Println(name)
	encoded, err := doc.Marshal()
	if err != nil {
		panic(err)
	}
	fmt.Print(string(encoded))
}
```

Exact stdout:

```text
[server]
server
type Port = uint16;
struct Server {
    host: string = "localhost";
    port: Port = 80;
};
const server = Server!{host = "edge", port = 80, extra = true};
default server;
```

Last reviewed: 2026-08-29
