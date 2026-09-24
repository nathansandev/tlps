package resolver

import (
	"fmt"
	"math"
	"strings"

	"github.com/nathansandev/tlps/go/ast"
	"github.com/nathansandev/tlps/go/lexer"
)

type valueStats struct {
	nodes           int
	depth           int
	arrayEntries    int
	mapEntries      int
	maxArrayEntries int
	maxMapEntries   int
	keyBytes        int64
	maxKeyBytes     int64
}

func measureValue(value *Value) valueStats {
	if value == nil {
		return valueStats{}
	}
	result := valueStats{nodes: 1, depth: 1}
	mergeValueStats := func(child valueStats, depth int) {
		result.nodes = saturatedAdd(result.nodes, child.nodes)
		if depth+child.depth > result.depth {
			result.depth = depth + child.depth
		}
		result.arrayEntries = saturatedAdd(result.arrayEntries, child.arrayEntries)
		result.mapEntries = saturatedAdd(result.mapEntries, child.mapEntries)
		if child.maxArrayEntries > result.maxArrayEntries {
			result.maxArrayEntries = child.maxArrayEntries
		}
		if child.maxMapEntries > result.maxMapEntries {
			result.maxMapEntries = child.maxMapEntries
		}
		result.keyBytes = saturatedAddInt64(result.keyBytes, child.keyBytes)
		if child.maxKeyBytes > result.maxKeyBytes {
			result.maxKeyBytes = child.maxKeyBytes
		}
	}
	if len(value.Children) != 0 {
		result.arrayEntries = saturatedAdd(result.arrayEntries, len(value.Children))
		if len(value.Children) > result.maxArrayEntries {
			result.maxArrayEntries = len(value.Children)
		}
	}
	for _, child := range value.Children {
		mergeValueStats(measureValue(child), 1)
	}
	if len(value.Entries) != 0 {
		result.mapEntries = saturatedAdd(result.mapEntries, len(value.Entries))
		if len(value.Entries) > result.maxMapEntries {
			result.maxMapEntries = len(value.Entries)
		}
		var objectKeyBytes int64
		for _, entry := range value.Entries {
			if entry == nil {
				continue
			}
			keyLength := int64(len([]byte(entry.Key)))
			result.keyBytes = saturatedAddInt64(result.keyBytes, keyLength)
			objectKeyBytes = saturatedAddInt64(objectKeyBytes, keyLength)
			if keyLength > result.maxKeyBytes {
				result.maxKeyBytes = keyLength
			}
			mergeValueStats(measureValue(entry.Value), 1)
		}
		if objectKeyBytes > result.maxKeyBytes {
			result.maxKeyBytes = objectKeyBytes
		}
	}
	var defaultKeyBytes int64
	for key, child := range value.DefaultFields {
		keyLength := int64(len([]byte(key)))
		result.keyBytes = saturatedAddInt64(result.keyBytes, keyLength)
		defaultKeyBytes = saturatedAddInt64(defaultKeyBytes, keyLength)
		if keyLength > result.maxKeyBytes {
			result.maxKeyBytes = keyLength
		}
		mergeValueStats(measureValue(child), 1)
	}
	if defaultKeyBytes > result.maxKeyBytes {
		result.maxKeyBytes = defaultKeyBytes
	}
	return result
}

func saturatedAdd(left, right int) int {
	maxInt := int(^uint(0) >> 1)
	if right > maxInt-left {
		return maxInt
	}
	return left + right
}

func saturatedAddInt64(left, right int64) int64 {
	maxInt64 := int64(^uint64(0) >> 1)
	if right > maxInt64-left {
		return maxInt64
	}
	return left + right
}

func (r *resolver) ensureValueNodes(pos lexer.Span, path string, count int) error {
	if count > r.limits.MaxValueNodes-r.valueCount {
		return r.problem(DiagLimit, PhaseResolution, pos, path, "value node limit exceeded")
	}
	return nil
}

func (r *resolver) cloneValueBudgeted(value *Value, span lexer.Span, path string) (*Value, error) {
	return r.cloneValueBudgetedAtDepth(value, span, path, 0)
}

func (r *resolver) cloneValueBudgetedChild(value *Value, span lexer.Span, path string) (*Value, error) {
	return r.cloneValueBudgetedAtDepth(value, span, path, 1)
}

func (r *resolver) cloneValueBudgetedAtDepth(value *Value, span lexer.Span, path string, depthOffset int) (*Value, error) {
	stats := measureValue(value)
	if stats.nodes > r.limits.MaxValueNodes-r.valueCount {
		return nil, r.problem(DiagLimit, PhaseResolution, span, path, "value node limit exceeded")
	}
	if stats.depth > 0 && stats.depth-1+depthOffset > r.limits.MaxDepth-r.depth {
		return nil, r.problem(DiagLimit, PhaseResolution, span, path, "maximum value depth exceeded")
	}
	if stats.maxArrayEntries > r.limits.MaxArrayEntries || stats.maxMapEntries > r.limits.MaxMapEntries {
		return nil, r.problem(DiagLimit, PhaseResolution, span, path, "collection entry limit exceeded")
	}
	if stats.arrayEntries > r.limits.MaxTotalArrayEntries-r.totalArrayEntries {
		return nil, r.problem(DiagLimit, PhaseResolution, span, path, "total array entry limit exceeded")
	}
	if stats.mapEntries > r.limits.MaxTotalMapEntries-r.totalMapEntries {
		return nil, r.problem(DiagLimit, PhaseResolution, span, path, "total map entry limit exceeded")
	}
	if stats.maxKeyBytes > r.limits.MaxKeyBytes {
		return nil, r.problem(DiagLimit, PhaseResolution, span, path, "object key byte limit exceeded")
	}
	r.valueCount += stats.nodes
	r.totalArrayEntries += stats.arrayEntries
	r.totalMapEntries += stats.mapEntries
	return cloneValue(value), nil
}

func (r *resolver) chargeExpandedValidation(value *Value) error {
	if value == nil {
		return nil
	}
	r.validation++
	if r.validation > r.limits.MaxValidationWork {
		return r.problem(DiagValidationLimit, PhaseValidation, value.Span, value.Path, "validation work limit exceeded")
	}
	for _, child := range value.Children {
		if err := r.chargeExpandedValidation(child); err != nil {
			return err
		}
	}
	for _, entry := range value.Entries {
		if entry != nil {
			if err := r.chargeExpandedValidation(entry.Value); err != nil {
				return err
			}
		}
	}
	return nil
}

func (r *resolver) resolveValue(node *ast.Value, expected *TypeRecord, path string) (*Value, error) {
	if node == nil { return nil, r.problem(DiagMalformed, PhaseSyntax, lexer.Span{}, path, "missing value") }
	if node.Err != "" || node.Kind == ast.ValueError { return nil, r.problem(DiagMalformed, PhaseSyntax, node.Span, path, firstNonEmpty(node.Err, "malformed value")) }
	r.valueCount++
	if r.valueCount > r.limits.MaxValueNodes { return nil, r.problem(DiagLimit, PhaseResolution, node.Span, path, "value node limit exceeded") }
	r.depth++
	if r.depth > r.limits.MaxDepth { r.depth--; return nil, r.problem(DiagLimit, PhaseResolution, node.Span, path, "maximum value depth exceeded") }
	defer func() { r.depth-- }()

	if node.Kind == ast.ValueRef {
		target, ok := r.values[node.Name]
		if !ok { return nil, r.problem(DiagUnknownName, PhaseResolution, node.NameSpan, path, "reference %q must refer to an earlier const", node.Name) }
		r.refWork++
		if r.refWork > r.limits.MaxConstReferenceWork { return nil, r.problem(DiagReferenceLimit, PhaseResolution, node.NameSpan, path, "constant reference work limit exceeded") }
		copy, err := r.cloneValueBudgeted(target, node.Span, path)
		if err != nil {
			return nil, err
		}
		copy.Span, copy.Pos = node.Span, r.position(node.Span.Start)
		setValuePaths(copy, path)
		if copy.Reference == "" { copy.Reference = node.Name }
		if copy.ReferenceTarget == nil { copy.ReferenceTarget = target }
		if r.current != nil { r.current.Dependencies = appendUnique(r.current.Dependencies, node.Name) }
		if expected != nil { if err := r.validateValue(copy, expected, path); err != nil { return nil, err } }
		if expected == nil {
			if err := r.chargeExpandedValidation(copy); err != nil { return nil, err }
		}
		return copy, nil
	}

	v := &Value{Span: node.Span, Pos: r.position(node.Span.Start), Path: path, State: StateExplicit}
	switch node.Kind {
	case ast.ValueNull:
		v.Category = CategoryNull
	case ast.ValueBool:
		v.Category, v.Bool = CategoryBool, node.Bool
	case ast.ValueString:
		if node.CookErr != "" {
			span := node.Span
			if span.Empty() {
				span = node.CookErrSpan
			}
			return nil, r.problem(DiagMalformed, PhaseSyntax, span, path, node.CookErr)
		}
		if len([]byte(node.Cooked)) > r.limits.MaxStringBytes { return nil, r.problem(DiagLimit, PhaseResolution, node.Span, path, "string length exceeds configured limit") }
		v.Category, v.String, v.RawString = CategoryString, node.Cooked, node.Raw
	case ast.ValueNumber:
		if !validNumberLexeme(node.Raw) { return nil, r.problem(DiagInvalidNumber, PhaseSyntax, node.Span, path, "invalid number literal %q", node.Raw) }
		if numberLimitError(node.Raw, r.limits) != nil { return nil, r.problem(DiagLimit, PhaseSyntax, node.Span, path, "number digit or exponent limit exceeded") }
		v.Category, v.RawNumber = CategoryNumber, node.Raw
	case ast.ValueArray:
		if len(node.Elements) > r.limits.MaxArrayEntries {
			span := node.Span
			if overflow := node.Elements[r.limits.MaxArrayEntries]; overflow != nil && !overflow.Span.Empty() {
				span = overflow.Span
			}
			return nil, r.problem(DiagLimit, PhaseResolution, span, path, "array entry limit exceeded")
		}
		if r.totalArrayEntries+len(node.Elements) > r.limits.MaxTotalArrayEntries { return nil, r.problem(DiagLimit, PhaseResolution, node.Span, path, "total array entry limit exceeded") }
		r.totalArrayEntries += len(node.Elements)
		v.Category, v.Children = CategoryArray, make([]*Value, 0, len(node.Elements))
		childExpected := arrayElement(expected)
		for i, child := range node.Elements {
			value, err := r.resolveValue(child, childExpected, joinValuePath(path, fmt.Sprintf("%d", i)))
			if err != nil {
				// Element failures during typed resolve never reach validateValue's
				// container repositioning. Type-mismatch only is moved to the array
				// literal opening bracket (shared type-mismatch fixture); string
				// element mismatches keep their content anchor (array-index path
				// fixtures). Other kinds keep the child span.
				r.repositionLast(node.Span)
				return nil, r.err()
			}
			v.Children = append(v.Children, value)
		}
	case ast.ValueObject:
		v.Category = CategoryObject
		if err := r.resolveEntries(v, node.Entries, mapElement(expected), path); err != nil { return nil, err }
	case ast.ValueStruct:
		return r.resolveStructValue(node, expected, path)
	default:
		return nil, r.problem(DiagMalformed, PhaseSyntax, node.Span, path, "unsupported value kind")
	}
	if expected == nil {
		if err := r.inferValue(v, path); err != nil { return nil, err }
	} else if err := r.validateValue(v, expected, path); err != nil { return nil, err }
	return v, nil
}

func (r *resolver) resolveEntries(out *Value, entries []*ast.Entry, element *TypeRecord, path string) error {
	if len(entries) > r.limits.MaxMapEntries {
		span := out.Span
		if overflow := entries[r.limits.MaxMapEntries]; overflow != nil {
			if overflow.Value != nil && !overflow.Value.Span.Empty() {
				span = overflow.Value.Span
			} else if !overflow.Span.Empty() {
				span = overflow.Span
			}
		}
		return r.problem(DiagLimit, PhaseResolution, span, path, "maximum object entry count exceeded")
	}
	if r.totalMapEntries+len(entries) > r.limits.MaxTotalMapEntries { return r.problem(DiagLimit, PhaseResolution, out.Span, path, "total map entry limit exceeded") }
	var keyBytes int64
	for _, source := range entries {
		if source == nil || source.Err != "" || source.Kind == ast.EntryError {
			continue
		}
		keyLength := int64(len([]byte(source.Key)))
		if keyLength > int64(r.limits.MaxStringBytes) {
			return r.problem(DiagLimit, PhaseResolution, source.KeySpan, path, "object key length exceeds configured limit")
		}
		if keyBytes > r.limits.MaxKeyBytes-keyLength {
			return r.problem(DiagLimit, PhaseResolution, source.KeySpan, path, "object key byte limit exceeded")
		}
		keyBytes += keyLength
	}
	r.totalMapEntries += len(entries)
	out.Entries = make([]*Entry, 0, len(entries))
	out.Keys = make([]string, 0, len(entries))
	out.QuotedKeys = make(map[string]bool, len(entries))
	out.KeySpans = make(map[string]lexer.Span, len(entries))
	for _, source := range entries {
		if source == nil || source.Err != "" || source.Kind == ast.EntryError { return r.problem(DiagMalformed, PhaseSyntax, entrySpan(source), path, "malformed object entry") }
		if len([]byte(source.Key)) > r.limits.MaxStringBytes { return r.problem(DiagLimit, PhaseResolution, source.KeySpan, path, "object key length exceeds configured limit") }
		if _, exists := out.QuotedKeys[source.Key]; exists || contains(out.Keys, source.Key) {
			return r.problem(DiagDuplicateKey, PhaseValidation, source.KeySpan, joinValuePath(path, pathSegment(source.Key)), "duplicate object key %q", source.Key)
		}
		childPath := joinValuePath(path, pathSegment(source.Key))
		value, err := r.resolveValue(source.Value, element, childPath)
		if err != nil {
			// Fresh snapshot after optional type-mismatch container reposition.
			r.repositionLast(out.Span)
			return r.err()
		}
		out.Keys = append(out.Keys, source.Key)
		out.QuotedKeys[source.Key], out.KeySpans[source.Key] = source.KeyQuoted, source.KeySpan
		out.Entries = append(out.Entries, &Entry{Key: source.Key, RawKey: source.KeyRaw, CookedKey: source.KeyCooked, Quoted: source.KeyQuoted, Span: source.Span, KeySpan: source.KeySpan, Value: value, State: StateExplicit})
	}
	return nil
}

func (r *resolver) resolveStructValue(node *ast.Value, expected *TypeRecord, path string) (*Value, error) {
	typ := r.types[node.StructName]
	if typ == nil || typ.Kind != TypeStruct { return nil, r.problem(DiagUnknownStruct, PhaseResolution, node.StructNameSpan, path, "unknown struct type %q", node.StructName) }
	def := typ.Struct
	state := StateExplicit
	if node.Forced { state = StateForced }
	entryCount := 0
	for _, field := range def.Fields {
		if field.Default != nil {
			entryCount++
		}
	}
	for _, source := range node.Entries {
		if source == nil {
			continue
		}
		alreadyDefault := false
		for _, field := range def.Fields {
			if field.Default != nil && field.Name == source.Key {
				alreadyDefault = true
				break
			}
		}
		if !alreadyDefault {
			entryCount++
		}
	}
	if entryCount > r.limits.MaxMapEntries {
		return nil, r.problem(DiagLimit, PhaseResolution, node.Span, path, "maximum object entry count exceeded")
	}
	if entryCount > r.limits.MaxTotalMapEntries-r.totalMapEntries {
		return nil, r.problem(DiagLimit, PhaseResolution, node.Span, path, "total map entry limit exceeded")
	}
	var keyBytes int64
	for _, field := range def.Fields {
		if field.Default == nil {
			continue
		}
		length := int64(len([]byte(field.Name)))
		if length > int64(r.limits.MaxStringBytes) || keyBytes > r.limits.MaxKeyBytes-length {
			return nil, r.problem(DiagLimit, PhaseResolution, field.NameSpan, joinValuePath(path, pathSegment(field.Name)), "object key byte limit exceeded")
		}
		keyBytes += length
	}
	for _, source := range node.Entries {
		if source == nil {
			continue
		}
		alreadyDefault := false
		for _, field := range def.Fields {
			if field.Default != nil && field.Name == source.Key {
				alreadyDefault = true
				break
			}
		}
		if alreadyDefault {
			continue
		}
		length := int64(len([]byte(source.Key)))
		if length > int64(r.limits.MaxStringBytes) || keyBytes > r.limits.MaxKeyBytes-length {
			return nil, r.problem(DiagLimit, PhaseResolution, source.KeySpan, joinValuePath(path, pathSegment(source.Key)), "object key byte limit exceeded")
		}
		keyBytes += length
	}
	r.totalMapEntries += entryCount
	v := &Value{Category: CategoryObject, Span: node.Span, Pos: r.position(node.Span.Start), StructName: node.StructName, Forced: node.Forced, Origin: "struct instantiation", Path: path, State: state, SuppliedFields: make(map[string]bool), DefaultFields: make(map[string]*Value)}
	for _, field := range def.Fields {
		if field.Default == nil { continue }
		value, err := r.cloneValueBudgetedChild(field.Default, field.Span, joinValuePath(path, pathSegment(field.Name)))
		if err != nil { return nil, err }
		if field.Type != nil {
			if err := r.validateValue(value, field.Type, joinValuePath(path, pathSegment(field.Name))); err != nil {
				return nil, err
			}
		}
		value.State = StateDefault
		v.DefaultFields[field.Name] = value
		v.Entries = append(v.Entries, &Entry{Key: field.Name, KeySpan: field.NameSpan, Span: field.Span, Value: value, State: StateDefault})
		v.Keys = append(v.Keys, field.Name)
	}
	if len(v.Entries) > r.limits.MaxMapEntries { return nil, r.problem(DiagLimit, PhaseResolution, node.Span, path, "maximum object entry count exceeded") }
	v.QuotedKeys, v.KeySpans = make(map[string]bool), make(map[string]lexer.Span)
	for _, entry := range v.Entries { v.KeySpans[entry.Key], v.QuotedKeys[entry.Key] = entry.KeySpan, entry.Quoted }
	seen := make(map[string]lexer.Span)
	for _, source := range node.Entries {
		if source == nil || source.Err != "" || source.Kind == ast.EntryError { return nil, r.problem(DiagMalformed, PhaseSyntax, entrySpan(source), path, "malformed struct entry") }
		if len([]byte(source.Key)) > r.limits.MaxStringBytes {
			return nil, r.problem(DiagLimit, PhaseResolution, source.KeySpan, joinValuePath(path, pathSegment(source.Key)), "object key length exceeds configured limit")
		}
		if prior, exists := seen[source.Key]; exists {
			d := r.newDiagnostic(DiagDuplicateField, PhaseValidation, source.KeySpan, joinValuePath(path, pathSegment(source.Key)), "duplicate field %q in struct %q", source.Key, node.StructName)
			r.addRelated(d, prior, "first field")
			return nil, r.err()
		}
		seen[source.Key] = source.KeySpan
		field := findField(def, source.Key)
		if field == nil && !node.Forced {
			return nil, r.problem(DiagUnknownField, PhaseValidation, source.KeySpan, joinValuePath(path, pathSegment(source.Key)), "field %q not defined in struct %q", source.Key, node.StructName)
		}
		var fieldType *TypeRecord
		if field != nil { fieldType = field.Type }
		value, err := r.resolveValue(source.Value, fieldType, joinValuePath(path, pathSegment(source.Key)))
		if err != nil {
			return nil, err
		}
		if field != nil && !field.ExplicitType {
			value.DeclaredType = nil
		}
		if field == nil { value.Extra, value.State = true, StateExtra; if err := r.inferValue(value, value.Path); err != nil { return nil, err } }
		if field != nil { value.State = StateExplicit }
		if index := entryIndex(v.Entries, source.Key); index >= 0 { v.Entries[index] = &Entry{Key: source.Key, RawKey: source.KeyRaw, CookedKey: source.KeyCooked, Quoted: source.KeyQuoted, Span: source.Span, KeySpan: source.KeySpan, Value: value, State: StateExplicit} } else { v.Keys = append(v.Keys, source.Key); v.Entries = append(v.Entries, &Entry{Key: source.Key, RawKey: source.KeyRaw, CookedKey: source.KeyCooked, Quoted: source.KeyQuoted, Span: source.Span, KeySpan: source.KeySpan, Value: value, State: StateExplicit}) }
		v.SuppliedFields[source.Key] = true
		delete(v.DefaultFields, source.Key)
		v.QuotedKeys[source.Key], v.KeySpans[source.Key] = source.KeyQuoted, source.KeySpan
	}
	for _, field := range def.Fields {
		if field.Required && !v.SuppliedFields[field.Name] {
			return nil, r.problem(DiagMissingField, PhaseValidation, node.Span, joinValuePath(path, pathSegment(field.Name)), "missing required field %q in struct %s", field.Name, node.StructName)
		}
		if field.Optional && !v.SuppliedFields[field.Name] && field.Default == nil { v.AbsentFields = append(v.AbsentFields, field.Name) }
	}
	v.Type, v.DynamicType = typ, typ
	if expected != nil { if err := r.validateValue(v, expected, path); err != nil { return nil, err } }
	return v, nil
}

func findField(def *StructRecord, name string) *FieldRecord { if def == nil { return nil }; for _, field := range def.Fields { if field.Name == name { return field } }; return nil }
func entryIndex(entries []*Entry, key string) int { for i, entry := range entries { if entry.Key == key { return i } }; return -1 }
func entrySpan(entry *ast.Entry) lexer.Span { if entry == nil { return lexer.Span{} }; return entry.Span }
func contains(values []string, value string) bool { for _, candidate := range values { if candidate == value { return true } }; return false }

func arrayElement(typ *TypeRecord) *TypeRecord { typ = unwrapAlias(typ); if typ != nil && typ.Kind == TypeArray && len(typ.Args) == 1 { return typ.Args[0] }; if typ != nil && typ.Kind == TypeTuple { return nil }; return nil }
func mapElement(typ *TypeRecord) *TypeRecord { typ = unwrapAlias(typ); if typ != nil && typ.Kind == TypeMap && len(typ.Args) == 1 { return typ.Args[0] }; return nil }
func unwrapAlias(typ *TypeRecord) *TypeRecord { for typ != nil && typ.Kind == TypeAlias { typ = typ.Underlying }; return typ }

func (r *resolver) inferValue(v *Value, path string) error {
	if v == nil || v.Type != nil { return nil }
	switch v.Category {
	case CategoryNull: v.Type = r.types[string(TypeNull)]
	case CategoryBool: v.Type = r.types[string(TypeBool)]
	case CategoryString: v.Type = r.types[string(TypeString)]
	case CategoryNumber: v.Type = r.types[string(TypeNumber)]
	case CategoryArray:
		if len(v.Children) == 0 { return r.problem(DiagEmptyInference, PhaseInference, v.Span, path, "empty array requires a contextual array or tuple type") }
		for _, child := range v.Children { if err := r.inferValue(child, child.Path); err != nil { return err } }
		element := v.Children[0].Type; homogeneous := element != nil
		for _, child := range v.Children[1:] { if !sameType(element, child.Type) { homogeneous = false; break } }
		if !homogeneous { element = r.types[string(TypeAny)] }
		v.Type = compositeType(TypeArray, []*TypeRecord{element}); v.Type.Mixed = !homogeneous
	case CategoryObject:
		if len(v.Entries) == 0 && v.StructName == "" { return r.problem(DiagEmptyInference, PhaseInference, v.Span, path, "empty map requires a contextual map or struct type") }
		for _, entry := range v.Entries { if err := r.inferValue(entry.Value, entry.Value.Path); err != nil { return err } }
		if v.StructName != "" { v.Type = r.types[v.StructName]; break }
		valueType := v.Entries[0].Value.Type; homogeneous := valueType != nil
		for _, entry := range v.Entries[1:] { if !sameType(valueType, entry.Value.Type) { homogeneous = false; break } }
		if !homogeneous { valueType = r.types[string(TypeAny)] }
		v.Type = compositeType(TypeMap, []*TypeRecord{valueType}); v.Type.Mixed = !homogeneous
	}
	v.DynamicType = v.Type
	return nil
}

func sameType(a, b *TypeRecord) bool { return a != nil && b != nil && a.Identity == b.Identity }

func (r *resolver) validateValue(v *Value, expected *TypeRecord, path string) error {
	if v == nil || expected == nil { return nil }
	r.validation++
	if r.validation > r.limits.MaxValidationWork { return r.problem(DiagValidationLimit, PhaseValidation, v.Span, path, "validation work limit exceeded") }
	base := unwrapAlias(expected)
	if expected.Kind == TypeAlias { if err := r.validateValue(v, expected.Underlying, path); err != nil { return err }; v.DeclaredType, v.Type = expected, expected; return nil }
	if base.Kind == TypeAny {
		if (v.Category == CategoryArray || v.Category == CategoryObject) && len(v.Children)+len(v.Entries) == 0 && v.StructName == "" { return r.problem(DiagEmptyInference, PhaseInference, v.Span, path, "empty collection requires a contextual type") }
		if v.Category == CategoryArray { for _, child := range v.Children { if err := r.validateValue(child, base, child.Path); err != nil { return err } } }
		if v.Category == CategoryObject { for _, entry := range v.Entries { if err := r.validateValue(entry.Value, base, entry.Value.Path); err != nil { return err } } }
		v.DeclaredType, v.Type = expected, expected; if v.DynamicType == nil { v.DynamicType = expected }; return nil
	}
	if base.Kind == TypeUnion { return r.validateUnion(v, expected, path) }
	switch base.Kind {
	case TypeNull: if v.Category != CategoryNull { return r.typeMismatch(v, expected, path) }
	case TypeBool: if v.Category != CategoryBool { return r.typeMismatch(v, expected, path) }
	case TypeString: if v.Category != CategoryString { return r.typeMismatch(v, expected, path) }
	case TypeNumber, TypeInt8, TypeInt16, TypeInt32, TypeInt64, TypeUint8, TypeUint16, TypeUint32, TypeUint64, TypeFloat32, TypeFloat64:
		if v.Category != CategoryNumber { return r.typeMismatch(v, expected, path) }
		if err := validateNumber(v.RawNumber, base.Kind, r.limits); err != nil { return r.problem(DiagNumericRange, PhaseValidation, v.Span, path, "number %q cannot be represented as %s", v.RawNumber, base.Kind) }
		if base.Kind == TypeFloat32 { f, _ := numberLexeme(v.RawNumber).float32(); if f == 0 { f = 0 }; v.FloatBits, v.HasFloatBits = uint64(math.Float32bits(f)), true }
		if base.Kind == TypeFloat64 { f, _ := numberLexeme(v.RawNumber).float64(); if f == 0 { f = 0 }; v.FloatBits, v.HasFloatBits = math.Float64bits(f), true }
	case TypeArray:
		if v.Category != CategoryArray { return r.typeMismatch(v, expected, path) }
		if v.Type != nil && v.Type.Kind == TypeArray && v.Type.Mixed && len(base.Args) == 1 && base.Args[0].Kind != TypeAny { return r.problem(DiagTypeMismatch, PhaseValidation, v.Span, path, "mixed array cannot be narrowed to %s", typeString(expected)) }
		for _, child := range v.Children {
			if err := r.validateValue(child, base.Args[0], child.Path); err != nil {
				// Fresh snapshot after optional type-mismatch container reposition.
				r.repositionLast(v.Span)
				return r.err()
			}
		}
	case TypeMap:
		if v.Category != CategoryObject || v.StructName != "" { return r.typeMismatch(v, expected, path) }
		if v.Type != nil && v.Type.Kind == TypeMap && v.Type.Mixed && base.Args[0].Kind != TypeAny { return r.problem(DiagTypeMismatch, PhaseValidation, v.Span, path, "mixed map cannot be narrowed to %s", typeString(expected)) }
		for _, entry := range v.Entries {
			if err := r.validateValue(entry.Value, base.Args[0], entry.Value.Path); err != nil {
				r.repositionLast(v.Span)
				return r.err()
			}
		}
	case TypeTuple:
		if v.Category != CategoryArray || len(v.Children) != len(base.Args) { return r.typeMismatch(v, expected, path) }
		for i, child := range v.Children {
			if err := r.validateValue(child, base.Args[i], child.Path); err != nil {
				r.repositionLast(v.Span)
				return r.err()
			}
		}
	case TypeOptional:
		return r.validateValue(v, base.Args[0], path)
	case TypeStruct:
		if v.Category != CategoryObject || v.StructName != base.Name { return r.typeMismatch(v, expected, path) }
		for _, entry := range v.Entries {
			field := findField(base.Struct, entry.Key)
			if field == nil && !v.Forced { return r.problem(DiagUnknownField, PhaseValidation, entry.KeySpan, entry.Value.Path, "field %q is not defined in struct %s", entry.Key, base.Name) }
			if field != nil {
				if err := r.validateValue(entry.Value, field.Type, entry.Value.Path); err != nil { return err }
				if !field.ExplicitType {
					entry.Value.DeclaredType = nil
				}
			}
		}
	case TypeEnum:
		if err := r.validateValue(v, base.Underlying, path); err != nil { return err }
		matched := false
		for _, member := range base.Enum.Members {
			equal, compareErr := equalValuesWithLimits(v, member.Value, r.limits)
			if compareErr != nil {
				return r.problem(DiagLimit, PhaseValidation, v.Span, path, "number comparison limit exceeded")
			}
			if equal { matched, v.EnumName, v.EnumMember = true, base.Name, member.Name; break }
		}
		if !matched { return r.problem(DiagTypeMismatch, PhaseValidation, v.Span, path, "value is not a declared member of enum %s", base.Name) }
	}
	v.DeclaredType, v.Type = expected, expected
	if v.DynamicType == nil { v.DynamicType = expected }
	return nil
}

func (r *resolver) typeMismatch(v *Value, expected *TypeRecord, path string) error {
	span := typeMismatchSpan(r.source, v)
	return r.problem(DiagTypeMismatch, PhaseValidation, span, path, "value of category %s cannot be assigned to %s", v.Category, typeString(expected))
}

// typeMismatchSpan anchors string mismatches on the first content byte inside
// the quotes (shared array-index-diagnostic fixture). Other categories keep the
// full value span so nested non-string mismatches can still move to the parent
// container opening delimiter.
func typeMismatchSpan(source []byte, v *Value) lexer.Span {
	if v == nil {
		return lexer.Span{}
	}
	span := v.Span
	if v.Category != CategoryString || span.Empty() {
		return span
	}
	start := span.Start
	if start < len(source) && source[start] == '"' {
		start++
	}
	if start > span.End {
		start = span.End
	}
	return lexer.Span{Start: start, End: span.End}
}

type unionCandidate struct { typ *TypeRecord; name string; path []string }

func candidates(typ *TypeRecord) []unionCandidate {
	var result []unionCandidate
	var visit func(*TypeRecord, []string)
	visit = func(current *TypeRecord, path []string) {
		if current == nil { return }
		if current.Kind == TypeAlias && current.Underlying != nil && current.Underlying.Kind == TypeUnion { next := append([]string(nil), path...); if current.Name != "" { next = append(next, current.Name) }; visit(current.Underlying, next); return }
		if current.Kind == TypeUnion { next := append([]string(nil), path...); if current.Name != "" { next = append(next, current.Name) }; for _, branch := range current.Branches { visit(branch, next) }; return }
		name := current.Name; next := append([]string(nil), path...); if name != "" { next = append(next, name) }; result = append(result, unionCandidate{current, name, next})
	}
	if typ.Kind == TypeUnion { for _, branch := range typ.Branches { visit(branch, nil) } } else { visit(typ, nil) }
	return result
}

func candidateCount(typ *TypeRecord) int {
	if typ == nil {
		return 0
	}
	if typ.Kind == TypeAlias && typ.Underlying != nil && typ.Underlying.Kind == TypeUnion {
		return candidateCount(typ.Underlying)
	}
	if typ.Kind == TypeUnion {
		count := 0
		for _, branch := range typ.Branches {
			count = saturatedAdd(count, candidateCount(branch))
		}
		return count
	}
	return 1
}

func (r *resolver) validateUnion(v *Value, expected *TypeRecord, path string) error {
	cs := candidates(expected); if len(cs) == 0 { return r.problem(DiagUnionNoMatch, PhaseValidation, v.Span, path, "union %s has no branches", typeString(expected)) }
	var discriminator string; var discPos lexer.Position; stripped := false
	var inherited *unionCandidate
	if requiresDiscriminator(expected) && v.Category == CategoryObject {
		if contains(v.Keys, "$type") { if len(v.Keys) == 0 || v.Keys[0] != "$type" || !v.QuotedKeys["$type"] { return r.problem(DiagInvalidDiscriminator, PhaseValidation, v.Span, path, "discriminated object union requires quoted \"$type\" as its first key") }; discriminator = entryValue(v, "$type").String; discPos = r.position(v.KeySpans["$type"].Start); if entryValue(v, "$type").Category != CategoryString { return r.problem(DiagInvalidDiscriminator, PhaseValidation, v.KeySpans["$type"], path, "union discriminator must be a string") }; stripped = true
		} else { identity := ""; if v.UnionBranch != "" { identity = v.UnionBranch } else if v.Type != nil { identity = v.Type.Identity }; for i := range cs { if cs[i].typ.Identity == identity { candidate := cs[i]; inherited = &candidate; discriminator, discPos = candidate.name, v.Pos; break } }; if inherited == nil { return r.problem(DiagInvalidDiscriminator, PhaseValidation, v.Span, path, "discriminated object union requires \"$type\" as its first key") } }
	}
	attempts := candidateCount(expected)
	if stripped || inherited != nil {
		attempts = 1
	}
	if attempts > r.limits.MaxUnionWork-r.unionWork {
		return r.problem(DiagUnionLimit, PhaseValidation, v.Span, path, "union work limit exceeded")
	}
	matches := make([]unionCandidate, 0, 1); var matched *Value; var selected error
	for _, candidate := range cs {
		if inherited != nil && candidate.typ.Identity != inherited.typ.Identity { continue }
		if stripped && candidate.name != discriminator { continue }
		r.unionWork++; if r.unionWork > r.limits.MaxUnionWork { return r.problem(DiagUnionLimit, PhaseValidation, v.Span, path, "union work limit exceeded") }
		// Speculative branch checks must not retain diagnostics from rejected
		// candidates. Only the final union outcome is reported.
		diagMark := len(r.result.Diagnostics)
		copy, err := r.cloneValueBudgeted(v, v.Span, path)
		if err != nil {
			return err
		}
		if stripped { removeDiscriminator(copy) }
		if err := r.validateValue(copy, candidate.typ, path); err != nil {
			budgetFailure := false
			for _, diagnostic := range r.result.Diagnostics[diagMark:] {
				if diagnostic.Kind == DiagLimit || diagnostic.Kind == DiagValidationLimit || diagnostic.Kind == DiagUnionLimit || diagnostic.Kind == DiagReferenceLimit || diagnostic.Kind == DiagTypeDepthLimit {
					budgetFailure = true
					break
				}
			}
			r.result.Diagnostics = r.result.Diagnostics[:diagMark]
			if budgetFailure {
				return err
			}
			if stripped || inherited != nil {
				selected = err
			}
			continue
		}
		matches, matched = append(matches, candidate), copy
	}
	if (stripped || inherited != nil) && len(matches) == 0 { if selected != nil { return r.problem(DiagDiscriminatorMismatch, PhaseValidation, v.Span, path, "discriminator %q does not match its value", discriminator) }; return r.problem(DiagUnknownDiscriminator, PhaseValidation, v.Span, path, "unknown union discriminator branch %q", discriminator) }
	if len(matches) == 0 { return r.problem(DiagUnionNoMatch, PhaseValidation, v.Span, path, "value does not match any branch of %s", typeString(expected)) }
	if len(matches) > 1 { return r.problem(DiagAmbiguousUnion, PhaseValidation, v.Span, path, "value matches multiple branches of %s", typeString(expected)) }
	*v = *matched; v.DeclaredType, v.Type, v.DynamicType = expected, expected, matches[0].typ; v.UnionBranch, v.UnionPath = matches[0].typ.Identity, append([]string(nil), matches[0].path...); if stripped || inherited != nil { v.Discriminator, v.DiscriminatorPos = discriminator, discPos }; return nil
}

func entryValue(v *Value, key string) *Value { for _, entry := range v.Entries { if entry.Key == key { return entry.Value } }; return &Value{} }
func removeDiscriminator(v *Value) {
	if v == nil { return }
	for i, entry := range v.Entries { if entry.Key == "$type" { v.Entries = append(v.Entries[:i], v.Entries[i+1:]...); break } }
	for i, key := range v.Keys { if key == "$type" { v.Keys = append(v.Keys[:i], v.Keys[i+1:]...); break } }
	delete(v.QuotedKeys, "$type")
	delete(v.KeySpans, "$type")
	v.Type, v.DeclaredType, v.DynamicType = nil, nil, nil
}

func equalValuesWithLimits(a, b *Value, limits Limits) (bool, error) {
	if a == nil || b == nil {
		return a == b, nil
	}
	if a.Category != b.Category {
		return false, nil
	}
	switch a.Category {
	case CategoryNull:
		return true, nil
	case CategoryBool:
		return a.Bool == b.Bool, nil
	case CategoryString:
		return a.String == b.String, nil
	case CategoryNumber:
		left, leftErr := decimalPartsForWithLimits(a.RawNumber, limits)
		right, rightErr := decimalPartsForWithLimits(b.RawNumber, limits)
		if leftErr != nil {
			return false, leftErr
		}
		if rightErr != nil {
			return false, rightErr
		}
		if left.digits == "0" || right.digits == "0" {
			return left.digits == "0" && right.digits == "0", nil
		}
		return left.negative == right.negative && left.digits == right.digits && left.scale.Cmp(right.scale) == 0, nil
	case CategoryArray:
		if len(a.Children) != len(b.Children) {
			return false, nil
		}
		for i := range a.Children {
			equal, err := equalValuesWithLimits(a.Children[i], b.Children[i], limits)
			if err != nil || !equal {
				return equal, err
			}
		}
		return true, nil
	case CategoryObject:
		if len(a.Entries) != len(b.Entries) {
			return false, nil
		}
		for _, entry := range a.Entries {
			equal, err := equalValuesWithLimits(entry.Value, entryValue(b, entry.Key), limits)
			if err != nil || !equal {
				return equal, err
			}
		}
		return true, nil
	default:
		return false, nil
	}
}

func cloneValue(v *Value) *Value {
	if v == nil { return nil }
	copy := *v
	copy.Children = make([]*Value, len(v.Children)); for i, child := range v.Children { copy.Children[i] = cloneValue(child) }
	copy.Entries = make([]*Entry, len(v.Entries)); for i, entry := range v.Entries { if entry != nil { ec := *entry; ec.Value = cloneValue(entry.Value); copy.Entries[i] = &ec } }
	copy.Keys = append([]string(nil), v.Keys...); copy.UnionPath = append([]string(nil), v.UnionPath...); copy.AbsentFields = append([]string(nil), v.AbsentFields...)
	if v.QuotedKeys != nil { copy.QuotedKeys = make(map[string]bool, len(v.QuotedKeys)); for k, value := range v.QuotedKeys { copy.QuotedKeys[k] = value } }
	if v.KeySpans != nil { copy.KeySpans = make(map[string]lexer.Span, len(v.KeySpans)); for k, value := range v.KeySpans { copy.KeySpans[k] = value } }
	if v.SuppliedFields != nil { copy.SuppliedFields = make(map[string]bool, len(v.SuppliedFields)); for k, value := range v.SuppliedFields { copy.SuppliedFields[k] = value } }
	if v.DefaultFields != nil { copy.DefaultFields = make(map[string]*Value, len(v.DefaultFields)); for k, value := range v.DefaultFields { copy.DefaultFields[k] = cloneValue(value) } }
	return &copy
}

func setValuePaths(value *Value, path string) {
	if value == nil {
		return
	}
	value.Path = path
	for index, child := range value.Children {
		setValuePaths(child, joinValuePath(path, fmt.Sprintf("%d", index)))
	}
	for _, entry := range value.Entries {
		if entry != nil {
			setValuePaths(entry.Value, joinValuePath(path, pathSegment(entry.Key)))
		}
	}
	for key, child := range value.DefaultFields {
		setValuePaths(child, joinValuePath(path, pathSegment(key)))
	}
}

func appendUnique(values []string, value string) []string { for _, current := range values { if current == value { return values } }; return append(values, value) }

// joinValuePath appends a path segment without a leading slash when parent is
// empty and without duplicating separators when parent already ends in '/'.
func joinValuePath(parent, segment string) string {
	switch {
	case parent == "" && segment == "":
		return ""
	case parent == "":
		return segment
	case segment == "":
		return parent
	case strings.HasSuffix(parent, "/"):
		return parent + segment
	default:
		return parent + "/" + segment
	}
}

func pathSegment(value string) string {
	if value == "" {
		return "_"
	}
	var escaped strings.Builder
	for _, r := range value {
		switch r {
		case '~':
			escaped.WriteString("~0")
		case '/':
			escaped.WriteString("~1")
		default:
			if r < 0x20 {
				fmt.Fprintf(&escaped, "\\u%04x", r)
			} else {
				escaped.WriteRune(r)
			}
		}
	}
	return escaped.String()
}
