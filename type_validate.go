package tlps

import (
	"fmt"
	"math"
	"math/big"
	"strings"

	"github.com/nathansandev/tlps/token"
)

func shallowValue(v *positionedValue) *positionedValue {
	if v == nil {
		return nil
	}
	copy := *v
	copy.array = append([]*positionedValue(nil), v.array...)
	copy.objectKeys = append([]string(nil), v.objectKeys...)
	copy.absentFields = append([]string(nil), v.absentFields...)
	if v.object != nil {
		copy.object = make(map[string]*positionedValue, len(v.object))
		for key, child := range v.object {
			copy.object[key] = child
		}
	}
	if v.keyPos != nil {
		copy.keyPos = make(map[string]token.Position, len(v.keyPos))
		for key, pos := range v.keyPos {
			copy.keyPos[key] = pos
		}
	}
	return &copy
}

func copyValueTree(v *positionedValue) *positionedValue {
	if v == nil {
		return nil
	}
	copy := *v
	if v.array != nil {
		copy.array = make([]*positionedValue, len(v.array))
		for i, child := range v.array {
			copy.array[i] = copyValueTree(child)
		}
	}
	if v.object != nil {
		copy.object = make(map[string]*positionedValue, len(v.object))
		for key, child := range v.object {
			copy.object[key] = copyValueTree(child)
		}
	}
	copy.keyPos = nil
	if v.keyPos != nil {
		copy.keyPos = make(map[string]token.Position, len(v.keyPos))
		for key, pos := range v.keyPos {
			copy.keyPos[key] = pos
		}
	}
	copy.objectKeys = append([]string(nil), v.objectKeys...)
	copy.absentFields = append([]string(nil), v.absentFields...)
	return &copy
}

func (d *decoder) inferValue(v *positionedValue) error {
	if v == nil {
		return nil
	}
	if v.typ != nil {
		return nil
	}
	if v.structName != "" {
		for _, key := range v.objectKeys {
			if err := d.inferValue(v.object[key]); err != nil {
				return err
			}
		}
		v.typ = d.typeRegistry[v.structName]
		if v.typ == nil {
			v.typ = namedType(TypeStruct, v.structName, nil)
		}
		v.dynamicType = v.typ
		return nil
	}
	switch v.kind {
	case valueNull:
		v.typ = BuiltinType("null")
	case valueBool:
		v.typ = BuiltinType("bool")
	case valueString:
		v.typ = BuiltinType("string")
	case valueNumber:
		if !validNumberLexeme(v.numberVal.String()) {
			return d.newDecodeError(v.pos, "invalid number literal %q", v.numberVal)
		}
		v.typ = BuiltinType("number")
	case valueArray:
		if len(v.array) == 0 {
			return d.newTaggedError(v.pos, ErrEmptyInference, "empty array requires a contextual array or tuple type")
		}
		for _, child := range v.array {
			if err := d.inferValue(child); err != nil {
				return err
			}
		}
		element := v.array[0].typ
		homogeneous := element != nil
		for _, child := range v.array[1:] {
			if !sameType(element, child.typ) {
				homogeneous = false
				break
			}
		}
		if !homogeneous {
			element = BuiltinType("any")
		}
		v.typ = compositeType(TypeArray, element)
		v.typ.mixed = !homogeneous
	case valueObject:
		if len(v.objectKeys) == 0 {
			return d.newTaggedError(v.pos, ErrEmptyInference, "empty map requires a contextual map or struct type")
		}
		for _, key := range v.objectKeys {
			if err := d.inferValue(v.object[key]); err != nil {
				return err
			}
		}
		valueType := v.object[v.objectKeys[0]].typ
		homogeneous := valueType != nil
		for _, key := range v.objectKeys[1:] {
			if !sameType(valueType, v.object[key].typ) {
				homogeneous = false
				break
			}
		}
		if !homogeneous {
			valueType = BuiltinType("any")
		}
		v.typ = compositeType(TypeMap, valueType)
		v.typ.mixed = !homogeneous
	}
	v.dynamicType = v.typ
	return nil
}

func (d *decoder) validateValue(v *positionedValue, expected *Type) error {
	if v == nil || expected == nil {
		return nil
	}
	if v.typ == nil {
		if err := d.inferValue(v); err != nil && v.kind != valueArray && v.kind != valueObject {
			return err
		}
	}
	if expected.kind == TypeAny {
		// `any` is not a concrete collection context: empty arrays and maps
		// have no inferable element type and must fail here, including when
		// nested inside a value validated under `any`.
		if v.kind == valueArray && len(v.array) == 0 {
			return d.newTaggedError(v.pos, ErrEmptyInference, "empty array requires a contextual array or tuple type")
		}
		if v.kind == valueObject && len(v.objectKeys) == 0 && v.structName == "" {
			return d.newTaggedError(v.pos, ErrEmptyInference, "empty map requires a contextual map or struct type")
		}
		if v.kind == valueArray {
			for _, child := range v.array {
				if err := d.validateValue(child, expected); err != nil {
					return err
				}
			}
		}
		if v.kind == valueObject {
			for _, key := range v.objectKeys {
				if err := d.validateValue(v.object[key], expected); err != nil {
					return err
				}
			}
		}
		if v.dynamicType == nil {
			v.dynamicType = v.typ
			if v.dynamicType == nil && v.kind == valueArray {
				v.dynamicType = compositeType(TypeArray, BuiltinType("any"))
			}
			if v.dynamicType == nil && v.kind == valueObject {
				v.dynamicType = compositeType(TypeMap, BuiltinType("any"))
			}
		}
		v.declaredType, v.typ = expected, expected
		return nil
	}
	if expected.kind == TypeAlias {
		if err := d.validateValue(v, expected.underlying); err != nil {
			return err
		}
		v.declaredType, v.typ = expected, expected
		return nil
	}
	if expected.kind == TypeUnion {
		matches := 0
		var matched *Type
		for _, branch := range expected.branches {
			candidate := copyValueTree(v)
			if err := d.validateValue(candidate, branch); err == nil {
				matches++
				matched = branch
			}
		}
		if matches == 0 {
			return d.newTaggedError(v.pos, ErrTypeMismatch, "value does not match exactly one branch of %s", expected.String())
		}
		if matches > 1 {
			return d.newTaggedError(v.pos, ErrAmbiguousType, "value matches multiple branches of %s", expected.String())
		}
		v.declaredType, v.typ = expected, expected
		v.dynamicType = matched
		v.unionBranch = matched.Identity()
		return nil
	}
	switch expected.kind {
	case TypeNull:
		if v.kind != valueNull {
			return d.typeMismatch(v, expected)
		}
	case TypeBool:
		if v.kind != valueBool {
			return d.typeMismatch(v, expected)
		}
	case TypeString:
		if v.kind != valueString {
			return d.typeMismatch(v, expected)
		}
	case TypeNumber, TypeInt8, TypeInt16, TypeInt32, TypeInt64, TypeUint8, TypeUint16, TypeUint32, TypeUint64, TypeFloat32, TypeFloat64:
		if v.kind != valueNumber {
			return d.typeMismatch(v, expected)
		}
		if err := validateNumeric(v.numberVal, expected.kind); err != nil {
			return d.newTaggedError(v.pos, numericSentinel(expected.kind), "%s", err)
		}
		if expected.kind == TypeFloat32 {
			converted, _ := v.numberVal.Float32()
			if converted == 0 {
				converted = 0
			}
			v.floatBits = uint64(math.Float32bits(converted))
		}
		if expected.kind == TypeFloat64 {
			converted, _ := v.numberVal.Float64()
			if converted == 0 {
				converted = 0
			}
			v.floatBits = math.Float64bits(converted)
		}
	case TypeArray:
		if v.kind != valueArray {
			return d.typeMismatch(v, expected)
		}
		if v.typ != nil && v.typ.kind == TypeArray && v.typ.mixed && expected.args[0].kind != TypeAny {
			return d.newTaggedError(v.pos, ErrTypeMismatch, "mixed array cannot be narrowed to %s", expected.String())
		}
		for _, child := range v.array {
			if err := d.validateValue(child, expected.args[0]); err != nil {
				return err
			}
		}
	case TypeMap:
		if v.kind != valueObject {
			return d.typeMismatch(v, expected)
		}
		if v.typ != nil && v.typ.kind == TypeMap && v.typ.mixed && expected.args[0].kind != TypeAny {
			return d.newTaggedError(v.pos, ErrTypeMismatch, "mixed map cannot be narrowed to %s", expected.String())
		}
		for _, key := range v.objectKeys {
			if err := d.validateValue(v.object[key], expected.args[0]); err != nil {
				return err
			}
		}
	case TypeTuple:
		if v.kind != valueArray || len(v.array) != len(expected.args) {
			return d.typeMismatch(v, expected)
		}
		for i, child := range v.array {
			if err := d.validateValue(child, expected.args[i]); err != nil {
				return fmt.Errorf("tuple position %d: %w", i, err)
			}
		}
	case TypeOptional:
		return d.validateValue(v, expected.args[0])
	case TypeStruct:
		if v.kind != valueObject || v.structName != expected.name {
			return d.typeMismatch(v, expected)
		}
		if def := d.structDefs.lookup(expected.name); def != nil {
			for _, key := range v.objectKeys {
				field := def.fieldDefs[key]
				if field == nil {
					if v.forced {
						continue
					}
					return d.newTaggedError(v.pos, ErrUnknownField, "field %q is not defined in struct %s", key, expected.name)
				}
				if field.typ != nil {
					if err := d.validateValue(v.object[key], field.typ); err != nil {
						return err
					}
				}
			}
		}
	case TypeEnum:
		if expected.enum == nil {
			return d.typeMismatch(v, expected)
		}
		if err := d.validateValue(v, expected.underlying); err != nil {
			return err
		}
		matched := false
		for _, member := range expected.enum.members {
			if equalPositionedValue(v, member.value) {
				matched = true
				v.enumName, v.enumMember = expected.name, member.name
				break
			}
		}
		if !matched {
			return d.newTaggedError(v.pos, ErrTypeMismatch, "value is not an explicit member of enum %s", expected.name)
		}
	}
	v.declaredType, v.typ = expected, expected
	if v.dynamicType == nil {
		v.dynamicType = expected
	}
	return nil
}

func equalPositionedValue(a, b *positionedValue) bool {
	if a == nil || b == nil {
		return a == b
	}
	if a.kind != b.kind {
		return false
	}
	switch a.kind {
	case valueNull:
		return true
	case valueString:
		return a.stringVal == b.stringVal
	case valueBool:
		return a.boolVal == b.boolVal
	case valueNumber:
		return a.numberVal.Equal(b.numberVal)
	case valueArray:
		if len(a.array) != len(b.array) {
			return false
		}
		for i := range a.array {
			if !equalPositionedValue(a.array[i], b.array[i]) {
				return false
			}
		}
	case valueObject:
		if len(a.object) != len(b.object) {
			return false
		}
		for key, child := range a.object {
			if !equalPositionedValue(child, b.object[key]) {
				return false
			}
		}
	}
	return true
}

func (d *decoder) typeMismatch(v *positionedValue, expected *Type) error {
	return d.newTaggedError(v.pos, ErrTypeMismatch, "value of category %s is not assignable to %s", valueCategory(v), expected.String())
}

func valueCategory(v *positionedValue) ValueCategory {
	if v == nil {
		return ""
	}
	switch v.kind {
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

func numericSentinel(kind TypeKind) error {
	if strings.HasPrefix(string(kind), "float") {
		return ErrNumericRange
	}
	return ErrNumericRange
}

func effectiveOptional(typ *Type) bool {
	for typ != nil && typ.kind == TypeAlias {
		typ = typ.underlying
	}
	return typ != nil && typ.kind == TypeOptional
}

func invalidOptionalNested(typ *Type) bool {
	if typ == nil {
		return false
	}
	if typ.kind == TypeAlias {
		return invalidOptionalNested(typ.underlying)
	}
	if typ.kind == TypeOptional {
		return effectiveOptional(typ.args[0]) || invalidOptionalNested(typ.args[0])
	}
	if typ.kind == TypeUnion {
		for _, branch := range typ.branches {
			if effectiveOptional(branch) || invalidOptionalNested(branch) {
				return true
			}
		}
	}
	for _, arg := range typ.args {
		if effectiveOptional(arg) || invalidOptionalNested(arg) {
			return true
		}
	}
	return false
}

// unguardedSelfReference reports whether a field type contains a path to the
// named struct that does not pass through a productive termination construct
// (optional, array, map, or a union containing null). Only guarded direct
// self-recursion is permitted while the struct declaration is provisional.
func unguardedSelfReference(typ *Type, selfName string) bool {
	var visit func(current *Type, guarded bool) bool
	visit = func(current *Type, guarded bool) bool {
		if current == nil {
			return false
		}
		if current.kind == TypeAlias {
			return visit(current.underlying, guarded)
		}
		if current.kind == TypeStruct && current.name == selfName {
			return !guarded
		}
		switch current.kind {
		case TypeOptional, TypeArray, TypeMap:
			for _, arg := range current.args {
				if visit(arg, true) {
					return true
				}
			}
			return false
		case TypeUnion:
			hasNull := false
			for _, branch := range current.branches {
				if branch.kind == TypeNull {
					hasNull = true
				}
			}
			for _, branch := range current.branches {
				if visit(branch, guarded || hasNull) {
					return true
				}
			}
			return false
		}
		for _, arg := range current.args {
			if visit(arg, guarded) {
				return true
			}
		}
		return false
	}
	return visit(typ, false)
}

func validateNumeric(number Number, kind TypeKind) error {
	switch kind {
	case TypeNumber:
		_, err := number.Rational()
		return err
	case TypeInt8, TypeInt16, TypeInt32, TypeInt64:
		value, err := number.Rational()
		if err != nil || !value.IsInt() {
			return fmt.Errorf("number %q is not an integer", number)
		}
		bits := map[TypeKind]int{TypeInt8: 8, TypeInt16: 16, TypeInt32: 32, TypeInt64: 64}[kind]
		min := big.NewInt(-1 << (bits - 1))
		max := new(big.Int).Sub(new(big.Int).Lsh(big.NewInt(1), uint(bits-1)), big.NewInt(1))
		if !value.Num().IsInt64() || value.Num().Cmp(min) < 0 || value.Num().Cmp(max) > 0 {
			return fmt.Errorf("number %q is outside %s range", number, kind)
		}
	case TypeUint8, TypeUint16, TypeUint32, TypeUint64:
		value, err := number.Rational()
		if err != nil || !value.IsInt() {
			return fmt.Errorf("number %q is not an integer", number)
		}
		bits := map[TypeKind]int{TypeUint8: 8, TypeUint16: 16, TypeUint32: 32, TypeUint64: 64}[kind]
		max := new(big.Int).Sub(new(big.Int).Lsh(big.NewInt(1), uint(bits)), big.NewInt(1))
		if value.Sign() < 0 || !value.Num().IsUint64() || value.Num().Cmp(max) > 0 {
			return fmt.Errorf("number %q is outside %s range", number, kind)
		}
	case TypeFloat32:
		v, err := number.Float32()
		if err != nil || math.IsInf(float64(v), 0) || math.IsNaN(float64(v)) {
			return fmt.Errorf("number %q cannot be represented as float32", number)
		}
	case TypeFloat64:
		v, err := number.Float64()
		if err != nil || math.IsInf(v, 0) || math.IsNaN(v) {
			return fmt.Errorf("number %q cannot be represented as float64", number)
		}
	}
	return nil
}
