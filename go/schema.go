package tlps

import "github.com/nathansandev/tlps/go/token"

// DeclarationKind identifies a top-level declaration.
type DeclarationKind string

const (
	DeclarationConst   DeclarationKind = "const"
	DeclarationStruct  DeclarationKind = "struct"
	DeclarationType    DeclarationKind = "type"
	DeclarationEnum    DeclarationKind = "enum"
	DeclarationDefault DeclarationKind = "default"
)

// SourceSpan is an immutable half-open source range associated with a
// declaration, value, or diagnostic. Start and End use scalar columns and
// UTF-8 byte offsets. End is the position immediately after the range.
type SourceSpan struct {
	Start token.Position
	End   token.Position
}

func pointSpan(pos token.Position) SourceSpan {
	return SourceSpan{Start: pos, End: pos}
}

func tokenSpan(tok token.Token) SourceSpan {
	end := tok.End
	if end == (token.Position{}) {
		end = tok.Position
	}
	return SourceSpan{Start: tok.Position, End: end}
}

// Declaration is an immutable top-level declaration record.
type Declaration struct {
	kind         DeclarationKind
	name         string
	index        int
	span         SourceSpan
	dependencies []string
	declaredType *Type
	inferredType *Type
	value        *valueNode
	refPos       token.Position
	structDef    *structDefinition
	alias        *Type
	enum         *enumDefinition
}

func (d *Declaration) Kind() DeclarationKind {
	if d == nil {
		return ""
	}
	return d.kind
}
func (d *Declaration) Name() string {
	if d == nil {
		return ""
	}
	return d.name
}
func (d *Declaration) Index() int {
	if d == nil {
		return -1
	}
	return d.index
}
func (d *Declaration) Span() SourceSpan {
	if d == nil {
		return SourceSpan{}
	}
	return d.span
}
func (d *Declaration) Dependencies() []string {
	if d == nil {
		return nil
	}
	return append([]string(nil), d.dependencies...)
}
func (d *Declaration) DeclaredType() *Type {
	if d == nil {
		return nil
	}
	return d.declaredType
}
func (d *Declaration) InferredType() *Type {
	if d == nil {
		return nil
	}
	return d.inferredType
}
func (d *Declaration) ResolvedType() *Type {
	if d == nil {
		return nil
	}
	if d.kind == DeclarationConst && d.value != nil {
		return d.value.typ
	}
	return d.inferredType
}
func (d *Declaration) Value() *Value {
	if d == nil || d.value == nil {
		return nil
	}
	node := shallowValue(d.value)
	node.declaredType = d.declaredType
	if d.refPos != (token.Position{}) {
		// A direct const reference retains the reference-site position and
		// origin on this view; the shared referenced node is untouched.
		node.pos = d.refPos
		node.span = SourceSpan{Start: d.refPos, End: d.refPos}
		node.origin = "const reference"
	}
	return &Value{node: node}
}
func (d *Declaration) Struct() *StructSchema {
	if d == nil || d.structDef == nil {
		return nil
	}
	return &StructSchema{def: d.structDef}
}
func (d *Declaration) Alias() *Type {
	if d == nil {
		return nil
	}
	return d.alias
}

// Type returns the named type description declared by a type declaration. It is
// also available for struct and enum declarations through InferredType.
func (d *Declaration) Type() *Type {
	if d == nil {
		return nil
	}
	if d.alias != nil {
		return d.alias
	}
	return d.inferredType
}
func (d *Declaration) Enum() *EnumSchema {
	if d == nil || d.enum == nil {
		return nil
	}
	return &EnumSchema{def: d.enum}
}

// Union returns the union type description for a union type declaration.
func (d *Declaration) Union() *UnionSchema {
	if d == nil || d.inferredType == nil || d.inferredType.kind != TypeUnion {
		return nil
	}
	return &UnionSchema{typ: d.inferredType}
}

// Schema is an immutable view of declarations and named type descriptions.
type Schema struct {
	declarations []*Declaration
	types        map[string]*Type
}

func (s *Schema) Declarations() []*Declaration {
	if s == nil {
		return nil
	}
	return append([]*Declaration(nil), s.declarations...)
}
func (s *Schema) Lookup(name string) *Type {
	if s == nil {
		return nil
	}
	if typ := s.types[name]; typ != nil {
		return typ
	}
	return BuiltinType(name)
}
func (s *Schema) Declaration(name string) *Declaration {
	if s == nil {
		return nil
	}
	for _, declaration := range s.declarations {
		if declaration.name == name {
			return declaration
		}
	}
	return nil
}
func (s *Schema) Types() []*Type {
	if s == nil {
		return nil
	}
	result := make([]*Type, 0, len(s.types)+len(builtinTypes))
	for _, name := range []string{"any", "null", "bool", "string", "number", "int8", "int16", "int32", "int64", "uint8", "uint16", "uint32", "uint64", "float32", "float64"} {
		result = append(result, builtinTypes[name])
	}
	for _, declaration := range s.declarations {
		if declaration.kind == DeclarationType || declaration.kind == DeclarationStruct || declaration.kind == DeclarationEnum {
			if typ := s.types[declaration.name]; typ != nil {
				result = append(result, typ)
			}
		}
	}
	return result
}

// StructSchema exposes a struct definition without exposing mutable parser
// maps or slices.
type StructSchema struct{ def *structDefinition }

func (s *StructSchema) Name() string {
	if s == nil || s.def == nil {
		return ""
	}
	return s.def.name
}
func (s *StructSchema) Fields() []*FieldSchema {
	if s == nil || s.def == nil {
		return nil
	}
	result := make([]*FieldSchema, 0, len(s.def.fields))
	for _, name := range s.def.fields {
		result = append(result, &FieldSchema{field: s.def.fieldDefs[name]})
	}
	return result
}

type FieldSchema struct{ field *fieldDefinition }

func (f *FieldSchema) Name() string {
	if f == nil || f.field == nil {
		return ""
	}
	return f.field.name
}
func (f *FieldSchema) Type() *Type {
	if f == nil || f.field == nil {
		return nil
	}
	return f.field.typ
}
func (f *FieldSchema) Required() bool { return f != nil && f.field != nil && f.field.required }
func (f *FieldSchema) Optional() bool {
	return f != nil && f.field != nil && effectiveOptional(f.field.typ)
}
func (f *FieldSchema) HasDefault() bool {
	return f != nil && f.field != nil && f.field.defaultValue != nil
}
func (f *FieldSchema) Default() *Value {
	if f == nil || f.field == nil || f.field.defaultValue == nil {
		return nil
	}
	return &Value{node: f.field.defaultValue}
}

type enumDefinition struct {
	name       string
	underlying *Type
	members    []enumMember
}
type enumMember struct {
	name  string
	value *valueNode
	pos   token.Position
}

type EnumSchema struct{ def *enumDefinition }

func (e *EnumSchema) Name() string {
	if e == nil || e.def == nil {
		return ""
	}
	return e.def.name
}

// UnderlyingType returns the primitive type used by the enum values.
func (e *EnumSchema) UnderlyingType() *Type {
	if e == nil || e.def == nil {
		return nil
	}
	return e.def.underlying
}
func (e *EnumSchema) Members() []EnumMember {
	if e == nil || e.def == nil {
		return nil
	}
	result := make([]EnumMember, len(e.def.members))
	for i, member := range e.def.members {
		result[i] = EnumMember{member: member}
	}
	return result
}

type EnumMember struct{ member enumMember }

func (m EnumMember) Name() string  { return m.member.name }
func (m EnumMember) Value() *Value { return &Value{node: m.member.value} }

// UnionSchema exposes a union type description without exposing mutable internals.
type UnionSchema struct{ typ *Type }

func (u *UnionSchema) Type() *Type {
	if u == nil {
		return nil
	}
	return u.typ
}

func (u *UnionSchema) Name() string {
	if u == nil || u.typ == nil {
		return ""
	}
	return u.typ.name
}
func (u *UnionSchema) Branches() []*Type {
	if u == nil || u.typ == nil {
		return nil
	}
	return u.typ.Branches()
}
func (u *UnionSchema) BranchNames() []string {
	if u == nil || u.typ == nil {
		return nil
	}
	return u.typ.BranchNames()
}
func (u *UnionSchema) RequiresDiscriminator() bool {
	return u != nil && u.typ != nil && u.typ.RequiresDiscriminator()
}
func (u *UnionSchema) DiscriminatorKey() string {
	if u == nil || u.typ == nil {
		return ""
	}
	return u.typ.DiscriminatorKey()
}

// ValueCategory is the basic category of a typed value.
type ValueCategory string

const (
	CategoryNull   ValueCategory = "null"
	CategoryBool   ValueCategory = "bool"
	CategoryString ValueCategory = "string"
	CategoryNumber ValueCategory = "number"
	CategoryArray  ValueCategory = "array"
	CategoryObject ValueCategory = "object"
)

// Value is an immutable typed value view.
type Value struct{ node *valueNode }

func (v *Value) Category() ValueCategory {
	if v == nil || v.node == nil {
		return ""
	}
	switch v.node.kind {
	case valueNull:
		return CategoryNull
	case valueBool:
		return CategoryBool
	case valueString:
		return CategoryString
	case valueNumber:
		return CategoryNumber
	case valueArray:
		return CategoryArray
	case valueObject:
		return CategoryObject
	}
	return ""
}
func (v *Value) Type() *Type {
	if v == nil || v.node == nil {
		return nil
	}
	return v.node.typ
}
func (v *Value) ResolvedType() *Type { return v.Type() }
func (v *Value) DeclaredType() *Type {
	if v == nil || v.node == nil {
		return nil
	}
	return v.node.declaredType
}
func (v *Value) DynamicType() *Type {
	if v == nil || v.node == nil {
		return nil
	}
	return v.node.dynamicType
}
func (v *Value) Position() token.Position {
	if v == nil || v.node == nil {
		return token.Position{}
	}
	return v.node.pos
}

// Path returns the JSON-pointer-like semantic path retained for diagnostics.
// The path is empty for a detached value view.
func (v *Value) Path() string {
	if v == nil || v.node == nil {
		return ""
	}
	return v.node.path
}
func (v *Value) Span() SourceSpan {
	if v == nil || v.node == nil {
		return SourceSpan{}
	}
	return v.node.span
}
func (v *Value) StringValue() (string, bool) {
	if v == nil || v.node == nil || v.node.kind != valueString {
		return "", false
	}
	return v.node.stringVal, true
}
func (v *Value) NumberValue() (Number, bool) {
	if v == nil || v.node == nil || v.node.kind != valueNumber {
		return "", false
	}
	return v.node.numberVal, true
}
func (v *Value) BoolValue() (bool, bool) {
	if v == nil || v.node == nil || v.node.kind != valueBool {
		return false, false
	}
	return v.node.boolVal, true
}
func (v *Value) NumberLexeme() string { n, _ := v.NumberValue(); return n.String() }
func (v *Value) Keys() []string {
	if v == nil || v.node == nil {
		return nil
	}
	return append([]string(nil), v.node.objectKeys...)
}
func (v *Value) ObjectKeys() []string { return v.Keys() }
func (v *Value) Child(key string) *Value {
	if v == nil || v.node == nil || v.node.object == nil {
		return nil
	}
	if child := v.node.object[key]; child != nil {
		return &Value{node: child}
	}
	return nil
}
func (v *Value) Index(index int) *Value {
	if v == nil || v.node == nil || v.node.kind != valueArray || index < 0 || index >= len(v.node.array) {
		return nil
	}
	return &Value{node: v.node.array[index]}
}
func (v *Value) Children() []*Value {
	if v == nil || v.node == nil {
		return nil
	}
	if v.node.kind == valueArray {
		result := make([]*Value, len(v.node.array))
		for i, child := range v.node.array {
			result[i] = &Value{node: child}
		}
		return result
	}
	if v.node.kind == valueObject {
		result := make([]*Value, 0, len(v.node.objectKeys))
		for _, key := range v.node.objectKeys {
			result = append(result, &Value{node: v.node.object[key]})
		}
		return result
	}
	return nil
}
func (v *Value) IsForced() bool { return v != nil && v.node != nil && v.node.forced }
func (v *Value) IsExtra() bool  { return v != nil && v.node != nil && v.node.extra }
func (v *Value) IsAbsent() bool { return v != nil && v.node != nil && v.node.absent }

// AbsentFields reports the optional struct fields that were omitted from an
// instantiation, in schema order. Absent fields are metadata only and are
// never exposed as logical object entries.
func (v *Value) AbsentFields() []string {
	if v == nil || v.node == nil {
		return nil
	}
	return append([]string(nil), v.node.absentFields...)
}

// IsFieldAbsent reports whether a struct field was omitted. An absent field
// has no logical child value and is distinct from an explicit null value.
func (v *Value) IsFieldAbsent(name string) bool {
	if v == nil || v.node == nil {
		return false
	}
	for _, absent := range v.node.absentFields {
		if absent == name {
			return true
		}
	}
	return false
}

// FieldPresent reports whether an object contains a logical child with name.
// It returns false for an omitted optional field and for an unknown key.
func (v *Value) FieldPresent(name string) bool {
	if v == nil || v.node == nil || v.node.object == nil {
		return false
	}
	_, ok := v.node.object[name]
	return ok
}
func (v *Value) EnumName() string {
	if v == nil || v.node == nil {
		return ""
	}
	return v.node.enumName
}
func (v *Value) EnumMember() string {
	if v == nil || v.node == nil {
		return ""
	}
	return v.node.enumMember
}
func (v *Value) StructName() string {
	if v == nil || v.node == nil {
		return ""
	}
	return v.node.structName
}
func (v *Value) UnionBranch() string {
	if v == nil || v.node == nil {
		return ""
	}
	return v.node.unionBranch
}
func (v *Value) UnionPath() []string {
	if v == nil || v.node == nil {
		return nil
	}
	return append([]string(nil), v.node.unionPath...)
}
func (v *Value) UnionDiscriminator() string {
	if v == nil || v.node == nil {
		return ""
	}
	return v.node.unionDiscriminator
}
func (v *Value) UnionDiscriminatorPosition() token.Position {
	if v == nil || v.node == nil {
		return token.Position{}
	}
	return v.node.unionDiscriminatorPos
}

// Origin reports the semantic origin of the value view, when one is retained.
func (v *Value) Origin() string {
	if v == nil || v.node == nil {
		return ""
	}
	return v.node.origin
}

// Reference returns the ultimate named constant referenced by this value, when
// the value originated from a constant reference. Nested references retain
// the referenced declaration so semantic inspection does not depend on source
// formatting or expansion.
func (v *Value) Reference() string {
	if v == nil || v.node == nil {
		return ""
	}
	return v.node.reference
}

// Equal compares typed semantic values. Number source lexemes and object
// insertion order do not participate in equality.
func (v *Value) Equal(other *Value) bool {
	if v == nil || other == nil {
		return v == other
	}
	return equalTypedValue(v.node, other.node)
}

func equalTypedValue(a, b *valueNode) bool {
	if !equalValueNodes(a, b) {
		return false
	}
	if a == nil || b == nil {
		return a == b
	}
	if !sameType(a.typ, b.typ) || a.forced != b.forced || a.extra != b.extra || a.absent != b.absent || a.enumName != b.enumName || a.enumMember != b.enumMember || a.unionBranch != b.unionBranch || a.unionDiscriminator != b.unionDiscriminator {
		return false
	}
	if len(a.unionPath) != len(b.unionPath) {
		return false
	}
	for i := range a.unionPath {
		if a.unionPath[i] != b.unionPath[i] {
			return false
		}
	}
	if len(a.absentFields) != len(b.absentFields) {
		return false
	}
	for i := range a.absentFields {
		if a.absentFields[i] != b.absentFields[i] {
			return false
		}
	}
	if numericKind(a.typ) == TypeFloat32 || numericKind(a.typ) == TypeFloat64 {
		if a.floatBits != b.floatBits {
			return false
		}
	}
	switch a.kind {
	case valueArray:
		for i := range a.array {
			if !equalTypedValue(a.array[i], b.array[i]) {
				return false
			}
		}
	case valueObject:
		for key, child := range a.object {
			if !equalTypedValue(child, b.object[key]) {
				return false
			}
		}
	}
	return true
}

func numericKind(typ *Type) TypeKind {
	for typ != nil && typ.kind == TypeAlias {
		typ = typ.underlying
	}
	if typ == nil {
		return ""
	}
	return typ.kind
}

// typesEqual compares type descriptions structurally. Type graphs are
// acyclic (aliases resolve backward and structs carry no underlying chain),
// so recursion terminates.
func typesEqual(a, b *Type) bool {
	if a == nil || b == nil {
		return a == b
	}
	if a.kind != b.kind || a.name != b.name || a.mixed != b.mixed || a.requiresDiscriminator != b.requiresDiscriminator {
		return false
	}
	if len(a.args) != len(b.args) || len(a.branches) != len(b.branches) {
		return false
	}
	for i := range a.args {
		if !typesEqual(a.args[i], b.args[i]) {
			return false
		}
	}
	for i := range a.branches {
		if !typesEqual(a.branches[i], b.branches[i]) {
			return false
		}
	}
	return typesEqual(a.underlying, b.underlying)
}

func structDefEqual(a, b *structDefinition) bool {
	if a == nil || b == nil {
		return a == b
	}
	if a.name != b.name || len(a.fields) != len(b.fields) {
		return false
	}
	for i, name := range a.fields {
		if name != b.fields[i] {
			return false
		}
		fa, fb := a.fieldDefs[name], b.fieldDefs[name]
		if fa == nil || fb == nil {
			return fa == fb
		}
		if fa.name != fb.name || fa.required != fb.required || !typesEqual(fa.typ, fb.typ) {
			return false
		}
		if !equalTypedValue(fa.defaultValue, fb.defaultValue) {
			return false
		}
	}
	return true
}

func enumDefEqual(a, b *enumDefinition) bool {
	if a == nil || b == nil {
		return a == b
	}
	if a.name != b.name || !typesEqual(a.underlying, b.underlying) || len(a.members) != len(b.members) {
		return false
	}
	for i := range a.members {
		if a.members[i].name != b.members[i].name || !equalTypedValue(a.members[i].value, b.members[i].value) {
			return false
		}
	}
	return true
}

// declarationEqual compares the complete semantic data of two declaration
// records: kind, name, dependencies, resolved types, value, struct fields,
// alias target, and enum members. Source spans and reference positions are
// source origin and do not participate.
func declarationEqual(a, b *Declaration) bool {
	if a == nil || b == nil {
		return a == b
	}
	if a.kind != b.kind || a.name != b.name {
		return false
	}
	if len(a.dependencies) != len(b.dependencies) {
		return false
	}
	for i := range a.dependencies {
		if a.dependencies[i] != b.dependencies[i] {
			return false
		}
	}
	if !typesEqual(a.declaredType, b.declaredType) || !typesEqual(a.inferredType, b.inferredType) || !typesEqual(a.alias, b.alias) {
		return false
	}
	if !equalTypedValue(a.value, b.value) {
		return false
	}
	if !structDefEqual(a.structDef, b.structDef) {
		return false
	}
	return enumDefEqual(a.enum, b.enum)
}
