package tlps

import "github.com/nathansandev/tlps/go/lexer"

// structDefinition is the root-owned semantic description of a nominal
// struct. Resolver DTOs are copied into this record before publication.
type structDefinition struct {
	name      string
	defaults  map[string]*valueRecord
	fieldPos  map[string]lexer.Position
	fields    []string
	fieldDefs map[string]*fieldDefinition
}

type fieldDefinition struct {
	name         string
	typ          *Type
	defaultValue *valueRecord
	required     bool
	explicitType bool
}

type valueKind uint8

const (
	valueNull valueKind = iota
	valueString
	valueNumber
	valueBool
	valueArray
	valueObject
)

// valueRecord is the immutable semantic value record retained by Document.
// Compound values can be shared by references, while every record and object
// key retains its source position for later typed-decoding diagnostics.
type valueRecord struct {
	kind                  valueKind
	pos                   lexer.Position
	span                  SourceSpan
	stringVal             string
	numberVal             Number
	boolVal               bool
	array                 []*valueRecord
	object                map[string]*valueRecord
	keyPos                map[string]lexer.Position
	keySpan               map[string]SourceSpan
	keyQuoted             map[string]bool
	objectKeys            []string
	absentFields          []string
	typ                   *Type
	declaredType          *Type
	dynamicType           *Type
	forced                bool
	extra                 bool
	absent                bool
	origin                string
	reference             string
	referenceTarget       *valueRecord
	structName            string
	enumName              string
	enumMember            string
	unionBranch           string
	unionPath             []string
	unionDiscriminator    string
	unionDiscriminatorPos lexer.Position
	floatBits             uint64
	path                  string
	suppliedFields        map[string]bool
	defaultFields         map[string]*valueRecord
}
