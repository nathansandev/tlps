package tlps

import (
	"errors"
	"fmt"
	"math"
	"math/big"
	"strings"

	"github.com/nathansandev/tlps/go/token"
)

const unionDiscriminatorKey = "$type"

type unionCandidate struct {
	typ  *Type
	name string
	path []string
}

// unionRequiresDiscriminator determines whether two object-valued branches
// can accept the same logical object. Nominal struct branches are separated
// by their retained identity; map branches can overlap on an empty object or
// on values accepted by both element types and therefore require metadata.
func unionRequiresDiscriminator(branches []*Type) bool {
	leaves := objectUnionLeaves(branches)
	for i := 0; i < len(leaves); i++ {
		for j := i + 1; j < len(leaves); j++ {
			if objectBranchesOverlap(leaves[i], leaves[j]) {
				return true
			}
		}
	}
	return false
}

func objectUnionLeaves(branches []*Type) []*Type {
	result := make([]*Type, 0, len(branches))
	seen := make(map[*Type]bool)
	var visit func(*Type)
	visit = func(typ *Type) {
		if typ == nil || seen[typ] {
			return
		}
		seen[typ] = true
		switch typ.kind {
		case TypeAlias:
			if typ.underlying != nil && typ.underlying.kind == TypeUnion {
				visit(typ.underlying)
				return
			}
			if acceptsObject(typ) {
				result = append(result, typ)
			}
		case TypeUnion:
			for _, branch := range typ.branches {
				visit(branch)
			}
		case TypeMap, TypeStruct:
			result = append(result, typ)
		}
	}
	for _, branch := range branches {
		visit(branch)
	}
	return result
}

func acceptsObject(typ *Type) bool {
	if typ == nil {
		return false
	}
	for typ.kind == TypeAlias {
		typ = typ.underlying
	}
	if typ == nil {
		return false
	}
	if typ.kind == TypeMap || typ.kind == TypeStruct {
		return true
	}
	if typ.kind == TypeUnion {
		return len(objectUnionLeaves(typ.branches)) != 0
	}
	return false
}

func objectBranchesOverlap(left, right *Type) bool {
	for left != nil && left.kind == TypeAlias {
		left = left.underlying
	}
	for right != nil && right.kind == TypeAlias {
		right = right.underlying
	}
	if left == nil || right == nil {
		return false
	}
	switch {
	case left.kind == TypeMap && right.kind == TypeMap:
		return true
	case left.kind == TypeStruct && right.kind == TypeStruct:
		return left.name == right.name
	default:
		return false
	}
}

func unionCandidates(typ *Type) []unionCandidate {
	var result []unionCandidate
	var visit func(*Type, []string)
	visit = func(current *Type, path []string) {
		if current == nil {
			return
		}
		switch current.kind {
		case TypeAlias:
			if current.underlying != nil && current.underlying.kind == TypeUnion {
				next := append([]string(nil), path...)
				if current.name != "" {
					next = append(next, current.name)
				}
				visit(current.underlying, next)
				return
			}
		case TypeUnion:
			next := append([]string(nil), path...)
			if current.name != "" {
				next = append(next, current.name)
			}
			for _, branch := range current.branches {
				visit(branch, next)
			}
			return
		}
		name := namedTypeName(current)
		next := append([]string(nil), path...)
		if name != "" {
			next = append(next, name)
		}
		result = append(result, unionCandidate{typ: current, name: name, path: next})
	}
	if typ != nil && typ.kind == TypeUnion {
		for _, branch := range typ.branches {
			visit(branch, nil)
		}
	} else {
		visit(typ, nil)
	}
	return result
}

func (d *decoder) validateUnionShape(typ *Type) error {
	if typ == nil {
		return nil
	}
	if typ.kind == TypeUnion {
		leaves := objectUnionLeaves(typ.branches)
		requires := unionRequiresDiscriminator(typ.branches)
		typ.requiresDiscriminator = requires
		if requires {
			for _, leaf := range leaves {
				if namedTypeName(leaf) == "" {
					return d.newTaggedError(d.curToken.Position, ErrInvalidDiscriminator, "object union %s requires stable named branches", typ.String())
				}
			}
		}
	}
	for _, arg := range typ.args {
		if err := d.validateUnionShape(arg); err != nil {
			return err
		}
	}
	for _, branch := range typ.branches {
		if err := d.validateUnionShape(branch); err != nil {
			return err
		}
	}
	return nil
}

func shallowValue(v *valueNode) *valueNode {
	if v == nil {
		return nil
	}
	copy := *v
	copy.array = append([]*valueNode(nil), v.array...)
	copy.objectKeys = append([]string(nil), v.objectKeys...)
	copy.absentFields = append([]string(nil), v.absentFields...)
	copy.unionPath = append([]string(nil), v.unionPath...)
	copy.path = v.path
	if v.suppliedFields != nil {
		copy.suppliedFields = make(map[string]bool, len(v.suppliedFields))
		for key, supplied := range v.suppliedFields {
			copy.suppliedFields[key] = supplied
		}
	}
	if v.defaultFields != nil {
		copy.defaultFields = make(map[string]*valueNode, len(v.defaultFields))
		for key, value := range v.defaultFields {
			copy.defaultFields[key] = value
		}
	}
	if v.object != nil {
		copy.object = make(map[string]*valueNode, len(v.object))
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
	if v.keyQuoted != nil {
		copy.keyQuoted = make(map[string]bool, len(v.keyQuoted))
		for key, quoted := range v.keyQuoted {
			copy.keyQuoted[key] = quoted
		}
	}
	return &copy
}

func copyValueTree(v *valueNode) *valueNode {
	if v == nil {
		return nil
	}
	copy := *v
	if v.array != nil {
		copy.array = make([]*valueNode, len(v.array))
		for i, child := range v.array {
			copy.array[i] = copyValueTree(child)
		}
	}
	if v.object != nil {
		copy.object = make(map[string]*valueNode, len(v.object))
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
	copy.keyQuoted = nil
	if v.keyQuoted != nil {
		copy.keyQuoted = make(map[string]bool, len(v.keyQuoted))
		for key, quoted := range v.keyQuoted {
			copy.keyQuoted[key] = quoted
		}
	}
	copy.objectKeys = append([]string(nil), v.objectKeys...)
	copy.absentFields = append([]string(nil), v.absentFields...)
	copy.unionPath = append([]string(nil), v.unionPath...)
	copy.path = v.path
	if v.suppliedFields != nil {
		copy.suppliedFields = make(map[string]bool, len(v.suppliedFields))
		for key, supplied := range v.suppliedFields {
			copy.suppliedFields[key] = supplied
		}
	}
	if v.defaultFields != nil {
		copy.defaultFields = make(map[string]*valueNode, len(v.defaultFields))
		for key, value := range v.defaultFields {
			copy.defaultFields[key] = value
		}
	}
	return &copy
}

func (d *decoder) inferValue(v *valueNode) error {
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
			return d.newValueError(v, "invalid number literal %q", v.numberVal)
		}
		v.typ = BuiltinType("number")
	case valueArray:
		if len(v.array) == 0 {
			return d.newTaggedValueError(v, ErrEmptyInference, "empty array requires a contextual array or tuple type")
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
			return d.newTaggedValueError(v, ErrEmptyInference, "empty map requires a contextual map or struct type")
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

func (d *decoder) validateValue(v *valueNode, expected *Type) error {
	if v == nil || expected == nil {
		return nil
	}
	if err := d.budget.chargeValidation(v.pos); err != nil {
		return d.valueTraversalError(v.pos, err)
	}
	if d.unionWorkDepth > 0 {
		if err := d.budget.chargeUnion(v.pos); err != nil {
			return d.valueTraversalError(v.pos, err)
		}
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
			return d.newTaggedValueError(v, ErrEmptyInference, "empty array requires a contextual array or tuple type")
		}
		if v.kind == valueObject && len(v.objectKeys) == 0 && v.structName == "" {
			return d.newTaggedValueError(v, ErrEmptyInference, "empty map requires a contextual map or struct type")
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
		return d.validateUnionValue(v, expected)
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
			diagnostic := d.newTaggedValueError(v, numericCause(expected.kind), "%s", err)
			diagnostic.pos = numericErrorPosition(diagnostic.pos)
			diagnostic.span = pointSpan(diagnostic.pos)
			return diagnostic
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
			return d.newTaggedValueError(v, ErrTypeMismatch, "mixed array cannot be narrowed to %s", expected.String())
		}
		for _, child := range v.array {
			if err := d.validateValue(child, expected.args[0]); err != nil {
				return d.repositionValidationError(err, v.pos)
			}
		}
	case TypeMap:
		if v.kind != valueObject || v.structName != "" {
			return d.typeMismatch(v, expected)
		}
		if v.typ != nil && v.typ.kind == TypeMap && v.typ.mixed && expected.args[0].kind != TypeAny {
			return d.newTaggedValueError(v, ErrTypeMismatch, "mixed map cannot be narrowed to %s", expected.String())
		}
		for _, key := range v.objectKeys {
			if err := d.validateValue(v.object[key], expected.args[0]); err != nil {
				return d.repositionValidationError(err, v.pos)
			}
		}
	case TypeTuple:
		if v.kind != valueArray || len(v.array) != len(expected.args) {
			return d.typeMismatch(v, expected)
		}
		for i, child := range v.array {
			if err := d.validateValue(child, expected.args[i]); err != nil {
				return d.repositionValidationError(fmt.Errorf("tuple position %d: %w", i, err), v.pos)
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
					return d.newTaggedValueError(v, ErrUnknownField, "field %q is not defined in struct %s", key, expected.name)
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
			if equalValueNodes(v, member.value) {
				matched = true
				v.enumName, v.enumMember = expected.name, member.name
				break
			}
		}
		if !matched {
			return d.newTaggedValueError(v, ErrTypeMismatch, "value is not a declared member of enum %s", expected.name)
		}
	}
	v.declaredType, v.typ = expected, expected
	if v.dynamicType == nil {
		v.dynamicType = expected
	}
	return nil
}

func (d *decoder) repositionValidationError(err error, pos token.Position) error {
	var decodeErr *decodeError
	if !errors.As(err, &decodeErr) {
		return err
	}
	return &decodeError{
		pos:      pos,
		span:     decodeErr.span,
		msg:      decodeErr.msg,
		context:  d.extractErrorContext(pos),
		cause:    decodeErr.cause,
		code:     decodeErr.code,
		phase:    decodeErr.phase,
		path:     decodeErr.path,
		related:  append([]RelatedSpan(nil), decodeErr.related...),
		severity: decodeErr.severity,
	}
}

func numericErrorPosition(pos token.Position) token.Position {
	if pos.Column > 1 {
		pos.Column--
		pos.Offset--
	}
	return pos
}

func (d *decoder) validateUnionValue(v *valueNode, expected *Type) error {
	candidates := unionCandidates(expected)
	if len(candidates) == 0 {
		return d.newTaggedValueError(v, ErrUnionNoMatch, "union %s has no branches", expected.String())
	}

	var discriminator string
	var discriminatorPos token.Position
	var stripped bool
	var inherited *unionCandidate
	if expected.requiresDiscriminator && v.kind == valueObject {
		if hasUnionDiscriminatorKey(v) {
			var err error
			discriminator, discriminatorPos, err = d.readUnionDiscriminator(v)
			if err != nil {
				return err
			}
			stripped = true
		} else if candidate, ok := inheritedUnionCandidate(v, candidates); ok {
			inherited = &candidate
			discriminator = candidate.name
			discriminatorPos = v.pos
		} else {
			return d.newTaggedValueError(v, ErrInvalidDiscriminator, "discriminated object union requires \"$type\" as its first key")
		}
	}

	matches := make([]unionCandidate, 0, 1)
	var matchedValue *valueNode
	var selectedFailure error
	failures := make([]string, 0, len(candidates))
	for _, candidate := range candidates {
		if inherited != nil && candidate.typ.Identity() != inherited.typ.Identity() {
			continue
		}
		if stripped && candidate.name != discriminator {
			continue
		}
		if err := d.budget.chargeUnion(v.pos); err != nil {
			return d.valueTraversalError(v.pos, err)
		}
		candidateValue := copyValueTree(v)
		if stripped {
			removeUnionDiscriminator(candidateValue)
		}
		d.unionWorkDepth++
		err := d.validateValue(candidateValue, candidate.typ)
		d.unionWorkDepth--
		if err != nil {
			if stripped || inherited != nil {
				selectedFailure = err
			}
			if len(failures) < 8 {
				label := candidate.name
				if label == "" {
					label = candidate.typ.String()
				}
				failures = append(failures, label+": "+err.Error())
			}
			continue
		}
		matches = append(matches, candidate)
		matchedValue = candidateValue
	}

	if (stripped || inherited != nil) && len(matches) == 0 {
		if selectedFailure != nil {
			return d.newTaggedValueError(v, ErrDiscriminatorMismatch, "discriminator %q does not match its value: %s", discriminator, selectedFailure)
		}
		err := d.newTaggedValueError(v, ErrUnknownDiscriminator, "unknown union discriminator branch %q in %s", discriminator, expected.String())
		err.pos = discriminatorPos
		err.span = pointSpan(discriminatorPos)
		return err
	}
	if len(matches) == 0 {
		message := fmt.Sprintf("value does not match any branch of %s", expected.String())
		if len(failures) != 0 {
			message += ": " + strings.Join(failures, "; ")
		}
		return d.newTaggedValueError(v, ErrUnionNoMatch, "%s", message)
	}
	if len(matches) > 1 {
		return d.newTaggedValueError(v, ErrAmbiguousType, "value matches multiple branches of %s: %s", expected.String(), unionCandidateNames(matches))
	}

	*v = *matchedValue
	v.declaredType = expected
	v.typ = expected
	v.dynamicType = matches[0].typ
	v.unionBranch = matches[0].typ.Identity()
	v.unionPath = append([]string(nil), matches[0].path...)
	if stripped || inherited != nil {
		v.unionDiscriminator = discriminator
		v.unionDiscriminatorPos = discriminatorPos
	}
	return nil
}

func hasUnionDiscriminatorKey(v *valueNode) bool {
	if v == nil || v.kind != valueObject {
		return false
	}
	_, ok := v.object[unionDiscriminatorKey]
	return ok
}

func inheritedUnionCandidate(v *valueNode, candidates []unionCandidate) (unionCandidate, bool) {
	if v == nil {
		return unionCandidate{}, false
	}
	identity := v.unionBranch
	if identity == "" && v.typ != nil {
		identity = v.typ.Identity()
	}
	if identity == "" {
		return unionCandidate{}, false
	}
	var match unionCandidate
	matched := 0
	for _, candidate := range candidates {
		if candidate.typ.Identity() == identity {
			match = candidate
			matched++
		}
	}
	return match, matched == 1
}

func (d *decoder) readUnionDiscriminator(v *valueNode) (string, token.Position, error) {
	if v == nil || v.kind != valueObject {
		return "", token.Position{}, nil
	}
	if len(v.objectKeys) == 0 || v.objectKeys[0] != unionDiscriminatorKey {
		return "", v.pos, d.newTaggedValueError(v, ErrInvalidDiscriminator, "discriminated object union requires \"$type\" as its first key")
	}
	if v.keyQuoted == nil || !v.keyQuoted[unionDiscriminatorKey] {
		return "", v.keyPos[unionDiscriminatorKey], d.newTaggedError(v.keyPos[unionDiscriminatorKey], ErrInvalidDiscriminator, "union discriminator must use a quoted \"$type\" key")
	}
	value := v.object[unionDiscriminatorKey]
	if value == nil || value.kind != valueString {
		return "", v.keyPos[unionDiscriminatorKey], d.newTaggedError(v.keyPos[unionDiscriminatorKey], ErrInvalidDiscriminator, "union discriminator must be a string")
	}
	return value.stringVal, v.keyPos[unionDiscriminatorKey], nil
}

func removeUnionDiscriminator(v *valueNode) {
	if v == nil || v.kind != valueObject {
		return
	}
	delete(v.object, unionDiscriminatorKey)
	delete(v.keyPos, unionDiscriminatorKey)
	delete(v.keyQuoted, unionDiscriminatorKey)
	for i, key := range v.objectKeys {
		if key == unionDiscriminatorKey {
			v.objectKeys = append(v.objectKeys[:i], v.objectKeys[i+1:]...)
			break
		}
	}
	// The discriminator is not logical map data. If the value was inferred
	// before union validation, that inference included the metadata child and
	// must not make the selected map branch appear permanently mixed.
	v.typ = nil
	v.declaredType = nil
	v.dynamicType = nil
}

func unionCandidateNames(candidates []unionCandidate) string {
	names := make([]string, len(candidates))
	for i, candidate := range candidates {
		if candidate.name == "" {
			names[i] = candidate.typ.String()
		} else {
			names[i] = candidate.name
		}
	}
	return strings.Join(names, ", ")
}

func equalValueNodes(a, b *valueNode) bool {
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
			if !equalValueNodes(a.array[i], b.array[i]) {
				return false
			}
		}
	case valueObject:
		if len(a.object) != len(b.object) {
			return false
		}
		for key, child := range a.object {
			if !equalValueNodes(child, b.object[key]) {
				return false
			}
		}
	}
	return true
}

func (d *decoder) typeMismatch(v *valueNode, expected *Type) error {
	return d.newTaggedValueError(v, ErrTypeMismatch, "value of category %s cannot be assigned to %s", valueCategory(v), expected.String())
}

func valueCategory(v *valueNode) ValueCategory {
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

func numericCause(kind TypeKind) error {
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
