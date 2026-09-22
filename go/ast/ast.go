// Package ast implements the unresolved syntax AST for TLPS source.
//
// The builder converts a complete CST (go/parser.Tree) into typed AST forms.
// This package performs no name resolution, schema lookup, type inference,
// declaration-order validation, default application, union selection, or
// reflection conversion. Names, types, references, defaults, and struct
// instantiations remain unresolved by spelling.
//
// Stage packages are importable like go/lexer but are not a supported root
// public API contract. The package does not import the root tlps package.
package ast

import (
	"github.com/nathansandev/tlps/go/lexer"
)

// Document is the unresolved AST for one source buffer.
type Document struct {
	// Source is the original input bytes retained from the parse tree.
	Source []byte

	// Declarations are top-level declarations in source order.
	Declarations []*Declaration

	// Diagnostics collects builder, parser, and scanner messages with spans.
	Diagnostics []Diagnostic

	// HasErrors is true when any diagnostic, missing token, error node, or
	// malformed construct was observed while building.
	HasErrors bool
}

// Diagnostic is an AST-layer message with a half-open byte span.
// It is independent of root tlps diagnostics; conversion is a later
// resolver concern.
type Diagnostic struct {
	Span    lexer.Span
	Message string
	Code    string
	Phase   string
	Origin  string
}

// DeclKind classifies a top-level declaration.
type DeclKind uint8

const (
	// DeclConst is a const declaration.
	DeclConst DeclKind = iota
	// DeclStruct is a struct declaration.
	DeclStruct
	// DeclType is a type alias declaration.
	DeclType
	// DeclEnum is an enum declaration.
	DeclEnum
	// DeclDefault is the optional final default selector.
	DeclDefault
	// DeclError is a top-level error or unrecoverable declaration shape that
	// remains representable with explicit provenance.
	DeclError
)

// String returns a stable name for the declaration kind.
func (k DeclKind) String() string {
	switch k {
	case DeclConst:
		return "const"
	case DeclStruct:
		return "struct"
	case DeclType:
		return "type"
	case DeclEnum:
		return "enum"
	case DeclDefault:
		return "default"
	case DeclError:
		return "error"
	default:
		return "unknown"
	}
}

// Declaration is one top-level unresolved declaration in source order.
//
// Only fields relevant to Kind are populated. Names and type spellings are
// retained without lookup. Err is non-empty when the declaration carries
// explicit error provenance from the CST.
type Declaration struct {
	Kind DeclKind
	Span lexer.Span

	// Name is the declaration or default-selector spelling. Empty when the
	// name token was missing or rejected.
	Name     string
	NameSpan lexer.Span

	// Const: optional explicit type and value.
	Type            *TypeExpr
	HasExplicitType bool
	Value           *Value

	// Struct: ordered fields.
	Fields []*StructField

	// Type alias body.
	Alias *TypeExpr

	// Enum: base type and ordered members.
	EnumBase    *TypeExpr
	EnumMembers []*EnumMember

	// Err carries error provenance for malformed recoverable nodes.
	Err string
}

// StructField is one field in a struct declaration body.
type StructField struct {
	Span            lexer.Span
	Name            string
	NameSpan        lexer.Span
	Type            *TypeExpr
	HasExplicitType bool
	Default         *Value
	Err             string
}

// EnumMember is one enum member with a string or number literal value.
type EnumMember struct {
	Span     lexer.Span
	Name     string
	NameSpan lexer.Span
	Value    *Value
	Err      string
}

// TypeKind classifies an unresolved type expression.
type TypeKind uint8

const (
	// TypeName is a bare type name spelling (builtin or user-defined).
	TypeName TypeKind = iota
	// TypeConstructor is array/map/tuple/optional with type arguments.
	TypeConstructor
	// TypeUnion is a pipe-separated chain of type primaries.
	TypeUnion
	// TypeError is a malformed type expression with provenance.
	TypeError
)

// String returns a stable name for the type expression kind.
func (k TypeKind) String() string {
	switch k {
	case TypeName:
		return "name"
	case TypeConstructor:
		return "constructor"
	case TypeUnion:
		return "union"
	case TypeError:
		return "error"
	default:
		return "unknown"
	}
}

// TypeExpr is an unresolved type expression.
//
// TypeName uses Name. TypeConstructor uses Name (constructor spelling) and
// Args. TypeUnion uses Branches (one entry per primary, source order).
type TypeExpr struct {
	Kind     TypeKind
	Span     lexer.Span
	Name     string
	NameSpan lexer.Span
	Args     []*TypeExpr
	Branches []*TypeExpr
	Err      string
}

// ValueKind classifies an unresolved value expression.
type ValueKind uint8

const (
	// ValueNull is the null literal.
	ValueNull ValueKind = iota
	// ValueBool is a boolean literal.
	ValueBool
	// ValueString is a string literal (raw lexeme plus cooked value).
	ValueString
	// ValueNumber is a numeric literal retained as a raw lexeme.
	ValueNumber
	// ValueRef is a bare identifier reference by spelling.
	ValueRef
	// ValueArray is an array literal.
	ValueArray
	// ValueObject is an anonymous object literal.
	ValueObject
	// ValueStruct is a syntactic struct instantiation Name{...} or Name!{...},
	// even when Name is undeclared.
	ValueStruct
	// ValueError is a malformed value with explicit provenance.
	ValueError
)

// String returns a stable name for the value kind.
func (k ValueKind) String() string {
	switch k {
	case ValueNull:
		return "null"
	case ValueBool:
		return "bool"
	case ValueString:
		return "string"
	case ValueNumber:
		return "number"
	case ValueRef:
		return "ref"
	case ValueArray:
		return "array"
	case ValueObject:
		return "object"
	case ValueStruct:
		return "struct"
	case ValueError:
		return "error"
	default:
		return "unknown"
	}
}

// Value is an unresolved value expression.
//
// Scalar fields are populated by kind:
//   - ValueBool uses Bool
//   - ValueString uses Raw (full lexeme including quotes), Cooked, and CookErr
//   - ValueNumber uses Raw only (no range or form classification)
//   - ValueRef uses Name / NameSpan
//   - ValueArray uses Elements
//   - ValueObject uses Entries
//   - ValueStruct uses StructName / StructNameSpan / Forced / Entries
type Value struct {
	Kind ValueKind
	Span lexer.Span

	Bool bool

	// Raw is the exact source lexeme for strings (with quotes) and numbers.
	Raw string
	// Cooked is the decoded string content when Kind is ValueString.
	Cooked string
	// CookErr is set when string cooking fails; Raw is still retained.
	CookErr string
	// CookErrSpan identifies the precise raw byte range that caused CookErr.
	CookErrSpan lexer.Span

	Name     string
	NameSpan lexer.Span

	Elements []*Value
	Entries  []*Entry

	StructName     string
	StructNameSpan lexer.Span
	// Forced is true for the Name!{...} form.
	Forced bool

	Err string
}

// EntryKind distinguishes object entries, struct-instantiation entries, and
// error placeholders.
type EntryKind uint8

const (
	// EntryObject is a key: value pair inside an anonymous object.
	EntryObject EntryKind = iota
	// EntryStruct is a key = value pair inside a struct instantiation.
	EntryStruct
	// EntryError is a malformed entry with provenance.
	EntryError
)

// String returns a stable name for the entry kind.
func (k EntryKind) String() string {
	switch k {
	case EntryObject:
		return "object"
	case EntryStruct:
		return "struct"
	case EntryError:
		return "error"
	default:
		return "unknown"
	}
}

// Entry is one object or struct-instantiation field binding.
//
// Bare identifier keys set Key to the identifier spelling and KeyQuoted false.
// Quoted keys set KeyQuoted true, retain KeyRaw (full lexeme with quotes),
// KeyCooked (decoded content), and Key (same as KeyCooked when cooking
// succeeds). Downstream union/discriminator logic needs the quoted distinction.
type Entry struct {
	Kind EntryKind
	Span lexer.Span

	Key        string
	KeySpan    lexer.Span
	KeyQuoted  bool
	KeyRaw     string
	KeyCooked  string
	KeyCookErr string
	KeyCookErrSpan lexer.Span

	Value *Value
	Err   string
}
