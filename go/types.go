package tlps

import "strings"

// TypeKind identifies a portable TLPS type descriptor.
type TypeKind string

const (
	TypeAny      TypeKind = "any"
	TypeNull     TypeKind = "null"
	TypeBool     TypeKind = "bool"
	TypeString   TypeKind = "string"
	TypeNumber   TypeKind = "number"
	TypeInt8     TypeKind = "int8"
	TypeInt16    TypeKind = "int16"
	TypeInt32    TypeKind = "int32"
	TypeInt64    TypeKind = "int64"
	TypeUint8    TypeKind = "uint8"
	TypeUint16   TypeKind = "uint16"
	TypeUint32   TypeKind = "uint32"
	TypeUint64   TypeKind = "uint64"
	TypeFloat32  TypeKind = "float32"
	TypeFloat64  TypeKind = "float64"
	TypeArray    TypeKind = "array"
	TypeMap      TypeKind = "map"
	TypeTuple    TypeKind = "tuple"
	TypeOptional TypeKind = "optional"
	TypeAlias    TypeKind = "alias"
	TypeEnum     TypeKind = "enum"
	TypeStruct   TypeKind = "struct"
	TypeUnion    TypeKind = "union"
)

// Type is an immutable, host-independent TLPS type descriptor. Composite
// descriptors retain their arguments and named descriptors retain identity.
type Type struct {
	kind                  TypeKind
	name                  string
	args                  []*Type
	branches              []*Type
	underlying            *Type
	enum                  *enumDefinition
	mixed                 bool
	requiresDiscriminator bool
	identity              string
}

func builtinType(kind TypeKind) *Type { return &Type{kind: kind, identity: string(kind)} }

var builtinTypes = func() map[string]*Type {
	m := make(map[string]*Type)
	for _, name := range []TypeKind{TypeAny, TypeNull, TypeBool, TypeString, TypeNumber,
		TypeInt8, TypeInt16, TypeInt32, TypeInt64, TypeUint8, TypeUint16, TypeUint32,
		TypeUint64, TypeFloat32, TypeFloat64} {
		m[string(name)] = builtinType(name)
	}
	return m
}()

// BuiltinType returns the shared descriptor for a builtin spelling.
func BuiltinType(name string) *Type { return builtinTypes[name] }

// Kind reports the descriptor kind.
func (t *Type) Kind() TypeKind {
	if t == nil {
		return ""
	}
	return t.kind
}

// Name reports the source-level name of a named descriptor.
func (t *Type) Name() string {
	if t == nil {
		return ""
	}
	return t.name
}

// String returns canonical portable syntax.
func (t *Type) String() string {
	if t == nil {
		return ""
	}
	if t.kind == TypeAlias || t.kind == TypeEnum || t.kind == TypeStruct || t.kind == TypeUnion {
		if t.kind == TypeUnion && t.name == "" {
			parts := make([]string, len(t.branches))
			for i, branch := range t.branches {
				parts[i] = branch.String()
			}
			return strings.Join(parts, " | ")
		}
		return t.name
	}
	if len(t.args) == 0 {
		return string(t.kind)
	}
	parts := make([]string, len(t.args))
	for i, arg := range t.args {
		parts[i] = arg.String()
	}
	return string(t.kind) + "<" + strings.Join(parts, ", ") + ">"
}

// Canonical is an alias for String.
func (t *Type) Canonical() string { return t.String() }

// Identity is stable across allocations and process-local parse operations.
func (t *Type) Identity() string {
	if t == nil {
		return ""
	}
	return t.identity
}

// Arguments returns a defensive copy of generic arguments.
func (t *Type) Arguments() []*Type {
	if t == nil {
		return nil
	}
	return append([]*Type(nil), t.args...)
}

// Branches returns a defensive copy of union branches.
func (t *Type) Branches() []*Type {
	if t == nil {
		return nil
	}
	return append([]*Type(nil), t.branches...)
}

// Underlying returns the terminal descriptor for an alias, when available.
func (t *Type) Underlying() *Type {
	if t == nil {
		return nil
	}
	return t.underlying
}

// IsMixed reports whether an array/map descriptor was permanently inferred as
// a mixed any collection.
func (t *Type) IsMixed() bool { return t != nil && t.mixed }

// RequiresDiscriminator reports whether object values validated against this
// union must carry the contextual "$type" metadata key.
func (t *Type) RequiresDiscriminator() bool {
	return t != nil && t.kind == TypeUnion && t.requiresDiscriminator
}

// DiscriminatorKey returns the metadata key used by a discriminated union.
func (t *Type) DiscriminatorKey() string {
	if t == nil || !t.RequiresDiscriminator() {
		return ""
	}
	return unionDiscriminatorKey
}

// BranchNames returns the stable names available for union branch selection.
// Unnamed branches are represented by an empty string.
func (t *Type) BranchNames() []string {
	if t == nil || t.kind != TypeUnion {
		return nil
	}
	result := make([]string, len(t.branches))
	for i, branch := range t.branches {
		result[i] = namedTypeName(branch)
	}
	return result
}

// Categories reports the underlying value categories accepted by the type.
func (t *Type) Categories() []ValueCategory {
	if t == nil {
		return nil
	}
	switch t.kind {
	case TypeAny:
		return []ValueCategory{CategoryNull, CategoryBool, CategoryString, CategoryNumber, CategoryArray, CategoryObject}
	case TypeNull:
		return []ValueCategory{CategoryNull}
	case TypeBool:
		return []ValueCategory{CategoryBool}
	case TypeString:
		return []ValueCategory{CategoryString}
	case TypeNumber, TypeInt8, TypeInt16, TypeInt32, TypeInt64, TypeUint8, TypeUint16, TypeUint32, TypeUint64, TypeFloat32, TypeFloat64:
		return []ValueCategory{CategoryNumber}
	case TypeEnum:
		if t.underlying != nil && t.underlying.kind == TypeString {
			return []ValueCategory{CategoryString}
		}
		return []ValueCategory{CategoryNumber}
	case TypeArray, TypeTuple:
		return []ValueCategory{CategoryArray}
	case TypeMap, TypeStruct:
		return []ValueCategory{CategoryObject}
	case TypeOptional:
		return nil
	case TypeAlias:
		return t.underlying.Categories()
	case TypeUnion:
		seen := make(map[ValueCategory]bool)
		var result []ValueCategory
		for _, branch := range t.branches {
			for _, category := range branch.Categories() {
				if !seen[category] {
					seen[category] = true
					result = append(result, category)
				}
			}
		}
		return result
	}
	return nil
}

// Equal compares descriptors by stable semantic identity.
func (t *Type) Equal(other *Type) bool { return sameType(t, other) }

// IdentityChain returns this named descriptor followed by alias underlying
// descriptors, without exposing mutable storage.
func (t *Type) IdentityChain() []*Type {
	result := make([]*Type, 0, 2)
	for current := t; current != nil; current = current.underlying {
		result = append(result, current)
		if current.kind != TypeAlias {
			break
		}
	}
	return result
}

func sameType(a, b *Type) bool {
	if a == nil || b == nil {
		return a == b
	}
	return a.identity == b.identity
}

func compositeType(kind TypeKind, args ...*Type) *Type {
	parts := make([]string, len(args))
	for i, arg := range args {
		parts[i] = arg.String()
	}
	return &Type{kind: kind, args: append([]*Type(nil), args...), identity: string(kind) + "<" + strings.Join(parts, ",") + ">"}
}

func unionType(branches []*Type, name string) *Type {
	copyBranches := append([]*Type(nil), branches...)
	identity := unionIdentity(copyBranches)
	if name != "" {
		identity = "union:" + name
	}
	return &Type{
		kind:                  TypeUnion,
		name:                  name,
		branches:              copyBranches,
		requiresDiscriminator: unionRequiresDiscriminator(copyBranches),
		identity:              identity,
	}
}

func namedType(kind TypeKind, name string, underlying *Type) *Type {
	return &Type{kind: kind, name: name, underlying: underlying, identity: string(kind) + ":" + name}
}

func namedTypeName(typ *Type) string {
	if typ == nil {
		return ""
	}
	switch typ.kind {
	case TypeAlias, TypeEnum, TypeStruct, TypeUnion:
		return typ.name
	default:
		return ""
	}
}
