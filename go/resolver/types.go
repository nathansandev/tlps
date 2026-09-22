// Package resolver resolves the unresolved go/ast representation into
// host-independent semantic records. It deliberately has no dependency on
// the root tlps package. The root package can adapt these records during a
// later publication step without retaining syntax-stage values.
package resolver

import "github.com/nathansandev/tlps/go/lexer"

// Phase identifies the semantic phase that produced a diagnostic.
type Phase string

const (
	PhaseSyntax     Phase = "syntax"
	PhaseResolution Phase = "resolution"
	PhaseInference  Phase = "inference"
	PhaseValidation Phase = "validation"
	PhaseBudget     Phase = "budget"
)

// Severity identifies diagnostic severity.
type Severity string

const (
	SeverityError Severity = "error"
	SeverityNote  Severity = "note"
)

// DiagnosticKind is intentionally a semantic category rather than a root
// package error value. A later adapter may map it to the public error table.
type DiagnosticKind string

const (
	DiagMalformed             DiagnosticKind = "malformed"
	DiagDuplicateDeclaration DiagnosticKind = "duplicate-declaration"
	DiagNameConflict         DiagnosticKind = "name-conflict"
	DiagUnknownName          DiagnosticKind = "unknown-name"
	DiagUnknownType          DiagnosticKind = "unknown-type"
	DiagUnknownStruct        DiagnosticKind = "unknown-struct"
	DiagDuplicateField       DiagnosticKind = "duplicate-field"
	DiagUnknownField         DiagnosticKind = "unknown-field"
	DiagMissingField         DiagnosticKind = "missing-required-field"
	DiagDuplicateKey         DiagnosticKind = "duplicate-key"
	DiagDuplicateBranch      DiagnosticKind = "duplicate-union-branch"
	DiagInvalidOptional      DiagnosticKind = "invalid-optional"
	DiagInvalidEnum          DiagnosticKind = "invalid-enum"
	DiagInvalidDiscriminator DiagnosticKind = "invalid-discriminator"
	DiagUnknownDiscriminator DiagnosticKind = "unknown-discriminator"
	DiagDiscriminatorMismatch DiagnosticKind = "discriminator-mismatch"
	DiagUnionNoMatch         DiagnosticKind = "union-no-match"
	DiagAmbiguousUnion       DiagnosticKind = "ambiguous-union"
	DiagTypeMismatch         DiagnosticKind = "type-mismatch"
	DiagNumericRange         DiagnosticKind = "numeric-range"
	DiagEmptyInference       DiagnosticKind = "empty-inference"
	DiagUnguardedRecursion   DiagnosticKind = "unguarded-recursion"
	DiagInvalidDefault       DiagnosticKind = "invalid-default"
	DiagLimit                DiagnosticKind = "limit"
	DiagTypeArity            DiagnosticKind = "type-arity"
	DiagInvalidNumber        DiagnosticKind = "invalid-number"
	DiagReservedName         DiagnosticKind = "reserved-name"
	DiagInvalidOptionalDefault DiagnosticKind = "invalid-optional-default"
	DiagDefaultTarget        DiagnosticKind = "default-target"
	DiagDefaultNotFinal      DiagnosticKind = "default-not-final"
	DiagDuplicateEnumMember  DiagnosticKind = "duplicate-enum-member"
	DiagValidationLimit      DiagnosticKind = "validation-limit"
	DiagUnionLimit           DiagnosticKind = "union-limit"
	DiagReferenceLimit       DiagnosticKind = "reference-limit"
	DiagTypeDepthLimit       DiagnosticKind = "type-depth-limit"
	DiagDiagnosticTruncated  DiagnosticKind = "diagnostic-truncated"
)

// RelatedSpan links a diagnostic to another source location, such as the
// first declaration in a duplicate-name diagnostic.
type RelatedSpan struct {
	Span  lexer.Span
	Pos   lexer.Position
	Label string
}

// Diagnostic is a structured, source-mappable resolver diagnostic.
type Diagnostic struct {
	Kind     DiagnosticKind
	Phase    Phase
	Severity Severity
	Message  string
	Span     lexer.Span
	Pos      lexer.Position
	Path     string
	Code     string
	Origin   string
	Related  []RelatedSpan
}

// DiagnosticsError exposes all resolver diagnostics through error while
// keeping the records available for a later root-package mapping.
type DiagnosticsError struct {
	Diagnostics []Diagnostic
}

func (e *DiagnosticsError) Error() string {
	if e == nil || len(e.Diagnostics) == 0 {
		return "resolver: semantic resolution failed"
	}
	first := e.Diagnostics[0]
	return "resolver: " + first.Message
}

// Limits is the bounded semantic budget owned by this stage. It is a subset
// of the root limits and is intentionally independent so the root can adapt
// its limits later without making this package import tlps.
type Limits struct {
	MaxDepth              int
	MaxTypeDepth          int
	MaxTypeNodes          int
	MaxDeclarations       int
	MaxIdentifierBytes    int
	MaxStructFields       int
	MaxMapEntries         int
	MaxArrayEntries       int
	MaxStringBytes        int
	MaxKeyBytes           int64
	MaxValueNodes         int
	MaxEnumMembers        int
	MaxUnionBranches      int
	MaxTotalStructFields  int
	MaxTotalEnumMembers   int
	MaxTotalUnionBranches int
	MaxTotalArrayEntries  int
	MaxTotalMapEntries    int
	MaxConstReferenceWork int
	MaxValidationWork     int
	MaxUnionWork          int
	MaxDiagnostics        int
	MaxRelatedSpans       int
	MaxNumberDigits       int
	MaxNumberExponent     int64
}

// DefaultLimits returns conservative budgets proportional to the existing
// implementation's semantic limits.
func DefaultLimits() Limits {
	return Limits{
		MaxDepth: 128, MaxTypeDepth: 128, MaxTypeNodes: 100000,
		MaxDeclarations: 10000, MaxIdentifierBytes: 1 << 20,
		MaxStructFields: 1024, MaxMapEntries: 100000, MaxArrayEntries: 100000,
		MaxStringBytes: 1 << 20, MaxKeyBytes: 10 << 20, MaxValueNodes: 1000000, MaxEnumMembers: 10000,
		MaxUnionBranches: 1024, MaxTotalStructFields: 100000,
		MaxTotalEnumMembers: 100000, MaxTotalUnionBranches: 100000,
		MaxTotalArrayEntries: 1000000, MaxTotalMapEntries: 1000000,
		MaxConstReferenceWork: 1000000, MaxValidationWork: 10000000,
		MaxUnionWork: 10000000, MaxDiagnostics: 128, MaxRelatedSpans: 256,
		MaxNumberDigits: 1000000, MaxNumberExponent: 1000000,
	}
}

func normalizeLimits(in Limits) Limits {
	d := DefaultLimits()
	if in.MaxDepth <= 0 { in.MaxDepth = d.MaxDepth }
	if in.MaxTypeDepth <= 0 { in.MaxTypeDepth = d.MaxTypeDepth }
	if in.MaxTypeNodes <= 0 { in.MaxTypeNodes = d.MaxTypeNodes }
	if in.MaxDeclarations <= 0 { in.MaxDeclarations = d.MaxDeclarations }
	if in.MaxIdentifierBytes <= 0 { in.MaxIdentifierBytes = d.MaxIdentifierBytes }
	if in.MaxStructFields <= 0 { in.MaxStructFields = d.MaxStructFields }
	if in.MaxMapEntries <= 0 { in.MaxMapEntries = d.MaxMapEntries }
	if in.MaxArrayEntries <= 0 { in.MaxArrayEntries = d.MaxArrayEntries }
	if in.MaxStringBytes <= 0 { in.MaxStringBytes = d.MaxStringBytes }
	if in.MaxKeyBytes <= 0 { in.MaxKeyBytes = d.MaxKeyBytes }
	if in.MaxValueNodes <= 0 { in.MaxValueNodes = d.MaxValueNodes }
	if in.MaxEnumMembers <= 0 { in.MaxEnumMembers = d.MaxEnumMembers }
	if in.MaxUnionBranches <= 0 { in.MaxUnionBranches = d.MaxUnionBranches }
	if in.MaxTotalStructFields <= 0 { in.MaxTotalStructFields = d.MaxTotalStructFields }
	if in.MaxTotalEnumMembers <= 0 { in.MaxTotalEnumMembers = d.MaxTotalEnumMembers }
	if in.MaxTotalUnionBranches <= 0 { in.MaxTotalUnionBranches = d.MaxTotalUnionBranches }
	if in.MaxTotalArrayEntries <= 0 { in.MaxTotalArrayEntries = d.MaxTotalArrayEntries }
	if in.MaxTotalMapEntries <= 0 { in.MaxTotalMapEntries = d.MaxTotalMapEntries }
	if in.MaxConstReferenceWork <= 0 { in.MaxConstReferenceWork = d.MaxConstReferenceWork }
	if in.MaxValidationWork <= 0 { in.MaxValidationWork = d.MaxValidationWork }
	if in.MaxUnionWork <= 0 { in.MaxUnionWork = d.MaxUnionWork }
	if in.MaxDiagnostics <= 0 { in.MaxDiagnostics = d.MaxDiagnostics }
	if in.MaxRelatedSpans <= 0 { in.MaxRelatedSpans = d.MaxRelatedSpans }
	if in.MaxNumberDigits <= 0 { in.MaxNumberDigits = d.MaxNumberDigits }
	if in.MaxNumberExponent <= 0 { in.MaxNumberExponent = d.MaxNumberExponent }
	return in
}

// TypeKind identifies a semantic type.
type TypeKind string

const (
	TypeAny TypeKind = "any"
	TypeNull TypeKind = "null"
	TypeBool TypeKind = "bool"
	TypeString TypeKind = "string"
	TypeNumber TypeKind = "number"
	TypeInt8 TypeKind = "int8"
	TypeInt16 TypeKind = "int16"
	TypeInt32 TypeKind = "int32"
	TypeInt64 TypeKind = "int64"
	TypeUint8 TypeKind = "uint8"
	TypeUint16 TypeKind = "uint16"
	TypeUint32 TypeKind = "uint32"
	TypeUint64 TypeKind = "uint64"
	TypeFloat32 TypeKind = "float32"
	TypeFloat64 TypeKind = "float64"
	TypeArray TypeKind = "array"
	TypeMap TypeKind = "map"
	TypeTuple TypeKind = "tuple"
	TypeOptional TypeKind = "optional"
	TypeAlias TypeKind = "alias"
	TypeEnum TypeKind = "enum"
	TypeStruct TypeKind = "struct"
	TypeUnion TypeKind = "union"
)

// TypeRecord is an independent semantic type graph.
type TypeRecord struct {
	Kind                  TypeKind
	Name                  string
	Identity              string
	Args                  []*TypeRecord
	Branches              []*TypeRecord
	Underlying            *TypeRecord
	Alias                 *TypeRecord
	Struct                *StructRecord
	Enum                  *EnumRecord
	Mixed                 bool
	RequiresDiscriminator bool
	Recursive             bool
	GuardedRecursion      bool
}

// FieldRecord describes one struct field in declaration order.
type FieldRecord struct {
	Name          string
	Span          lexer.Span
	NameSpan      lexer.Span
	Type          *TypeRecord
	Default       *Value
	Required      bool
	Optional      bool
	HasDefault    bool
	ExplicitType  bool
}

// StructRecord describes a resolved nominal struct.
type StructRecord struct {
	Name   string
	Span   lexer.Span
	Fields []*FieldRecord
}

// EnumMemberRecord describes one validated enum member.
type EnumMemberRecord struct {
	Name     string
	Span     lexer.Span
	NameSpan lexer.Span
	Value    *Value
}

// EnumRecord describes a validated enum and its ordered members.
type EnumRecord struct {
	Name       string
	Span       lexer.Span
	Underlying *TypeRecord
	Members    []*EnumMemberRecord
}

// ValueCategory is the semantic value category independent of Go types.
type ValueCategory string

const (
	CategoryNull ValueCategory = "null"
	CategoryBool ValueCategory = "bool"
	CategoryString ValueCategory = "string"
	CategoryNumber ValueCategory = "number"
	CategoryArray ValueCategory = "array"
	CategoryObject ValueCategory = "object"
)

// ValueState records how a value relates to a schema or source declaration.
type ValueState string

const (
	StateExplicit ValueState = "explicit"
	StateDefault ValueState = "default"
	StateForced   ValueState = "forced"
	StateExtra    ValueState = "extra"
	StateAbsent   ValueState = "absent"
)

// Entry is an ordered object or struct field binding.
type Entry struct {
	Key       string
	RawKey    string
	CookedKey string
	Quoted    bool
	Span      lexer.Span
	KeySpan   lexer.Span
	Value     *Value
	State     ValueState
}

// Value is a resolver-owned, deep-copyable semantic value record.
type Value struct {
	Category       ValueCategory
	Span           lexer.Span
	Pos            lexer.Position
	RawNumber      string
	String         string
	RawString      string
	Bool           bool
	Type           *TypeRecord
	DeclaredType   *TypeRecord
	DynamicType    *TypeRecord
	Children       []*Value
	Entries        []*Entry
	Keys           []string
	QuotedKeys     map[string]bool
	KeySpans       map[string]lexer.Span
	StructName     string
	EnumName       string
	EnumMember     string
	UnionBranch    string
	UnionPath      []string
	Discriminator  string
	DiscriminatorPos lexer.Position
	Forced         bool
	Extra          bool
	Absent         bool
	AbsentFields   []string
	SuppliedFields map[string]bool
	DefaultFields  map[string]*Value
	State          ValueState
	Origin         string
	Reference      string
	ReferenceTarget *Value
	Path           string
	FloatBits      uint64
	HasFloatBits   bool
}

// Declaration is the ordered semantic declaration DTO.
type Declaration struct {
	Index        int
	Kind         string
	Name         string
	Span         lexer.Span
	NameSpan     lexer.Span
	Dependencies []string
	DeclaredType *TypeRecord
	InferredType *TypeRecord
	Value        *Value
	Alias        *TypeRecord
	Struct       *StructRecord
	Enum         *EnumRecord
	ReferencePos lexer.Position
}

// Result is the complete resolver-owned semantic graph for one AST document.
type Result struct {
	Declarations []*Declaration
	Names        []string
	Values       map[string]*Value
	Types        map[string]*TypeRecord
	DefaultName  string
	Default      *Value
	Diagnostics  []Diagnostic
}
