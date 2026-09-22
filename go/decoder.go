package tlps

import (
	"bytes"
	"errors"
	"fmt"
	"reflect"
	"sort"
	"strings"

	"github.com/nathansandev/tlps/go/lexer"
)

const maxFieldMapCacheSize = 128

// diagnosticPathSegment escapes a value key for use inside a diagnostic path,
// following the JSON Pointer escaping rules.
func diagnosticPathSegment(value string) string {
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

type traversalError struct {
	pos   lexer.Position
	msg   string
	code  DiagnosticCode
	phase DiagnosticPhase
}

func (e *traversalError) Error() string { return e.msg }

type traversalBudget struct {
	nodes           int
	depth           int
	limit           int
	maxDepth        int
	validationWork  int
	unionWork       int
	referenceWork   int
	conversionNodes int
	arrayEntries    int
	mapEntries      int
	structFields    int
	enumMembers     int
	unionBranches   int
	limits          Limits
}

func newTraversalBudget(limits Limits) *traversalBudget {
	return &traversalBudget{limit: limits.MaxValueNodes, maxDepth: limits.MaxDepth, limits: limits}
}

func (b *traversalBudget) enter(pos lexer.Position, phase string) error {
	if b.nodes >= b.limit {
		return &traversalError{
			pos:   pos,
			msg:   "value node limit exceeded during " + phase,
			code:  CodeLimit,
			phase: phaseForTraversal(phase),
		}
	}
	b.depth++
	if b.depth > b.maxDepth {
		b.depth--
		return &traversalError{
			pos:   pos,
			msg:   "maximum value depth exceeded during " + phase,
			code:  CodeLimit,
			phase: phaseForTraversal(phase),
		}
	}
	b.nodes++
	return nil
}

func (b *traversalBudget) leave() { b.depth-- }

func (b *traversalBudget) chargeValidation(pos lexer.Position) error {
	b.validationWork++
	if b.validationWork > b.limits.MaxValidationWork {
		return &traversalError{pos: pos, msg: "validation work limit exceeded", code: CodeValidationLimit, phase: PhaseValidation}
	}
	return nil
}

func (b *traversalBudget) chargeUnion(pos lexer.Position) error {
	b.unionWork++
	if b.unionWork > b.limits.MaxUnionWork {
		return &traversalError{pos: pos, msg: "union work limit exceeded", code: CodeUnionLimit, phase: PhaseValidation}
	}
	return nil
}

func (b *traversalBudget) chargeReference(pos lexer.Position) error {
	b.referenceWork++
	if b.referenceWork > b.limits.MaxConstReferenceWork {
		return &traversalError{pos: pos, msg: "constant reference work limit exceeded", code: CodeReferenceLimit, phase: PhaseResolution}
	}
	return nil
}

func (b *traversalBudget) chargeConversion(pos lexer.Position) error {
	if b.conversionNodes >= b.limits.MaxConversionNodes {
		return &traversalError{pos: pos, msg: "conversion node limit exceeded", code: CodeLimit, phase: PhaseConversion}
	}
	b.conversionNodes++
	return nil
}

func (b *traversalBudget) preflightConversion(pos lexer.Position) error {
	if b.nodes >= b.limit {
		return &traversalError{pos: pos, msg: "value node limit exceeded during typed decoding", code: CodeLimit, phase: PhaseConversion}
	}
	if b.depth >= b.maxDepth {
		return &traversalError{pos: pos, msg: "maximum value depth exceeded during typed decoding", code: CodeLimit, phase: PhaseConversion}
	}
	if b.conversionNodes >= b.limits.MaxConversionNodes {
		return &traversalError{pos: pos, msg: "conversion node limit exceeded", code: CodeLimit, phase: PhaseConversion}
	}
	return nil
}

func (b *traversalBudget) preflightConversionCount(pos lexer.Position, count int) error {
	if count > b.limits.MaxConversionNodes-b.conversionNodes {
		return &traversalError{pos: pos, msg: "conversion node limit exceeded", code: CodeLimit, phase: PhaseConversion}
	}
	return nil
}

func (b *traversalBudget) enterConversion(pos lexer.Position, phase string) error {
	if err := b.enter(pos, phase); err != nil {
		return err
	}
	if err := b.chargeConversion(pos); err != nil {
		b.leave()
		return err
	}
	return nil
}

func (b *traversalBudget) chargeCollection(pos lexer.Position, count int, limit int, total *int, totalLimit int, kind string, phase DiagnosticPhase) error {
	if count < 0 || count > limit {
		return &traversalError{pos: pos, msg: kind + " entry limit exceeded", code: CodeLimit, phase: phase}
	}
	if count > totalLimit-*total {
		return &traversalError{pos: pos, msg: "total " + kind + " entry limit exceeded", code: CodeLimit, phase: phase}
	}
	*total += count
	return nil
}

func (b *traversalBudget) chargeArray(pos lexer.Position, count int, phase DiagnosticPhase) error {
	return b.chargeCollection(pos, count, b.limits.MaxArrayEntries, &b.arrayEntries, b.limits.MaxTotalArrayEntries, "array", phase)
}

func (b *traversalBudget) chargeMap(pos lexer.Position, count int, phase DiagnosticPhase) error {
	return b.chargeCollection(pos, count, b.limits.MaxMapEntries, &b.mapEntries, b.limits.MaxTotalMapEntries, "map", phase)
}

func (b *traversalBudget) chargeStructFields(pos lexer.Position, count int, phase DiagnosticPhase) error {
	if count < 0 || count > b.limits.MaxStructFields {
		return &traversalError{pos: pos, msg: "struct field limit exceeded", code: CodeLimit, phase: phase}
	}
	if count > b.limits.MaxTotalStructFields-b.structFields {
		return &traversalError{pos: pos, msg: "total struct field limit exceeded", code: CodeLimit, phase: phase}
	}
	b.structFields += count
	return nil
}

func (b *traversalBudget) chargeKeys(pos lexer.Position, keys []string, phase DiagnosticPhase) error {
	var total int64
	for _, key := range keys {
		length := int64(len([]byte(key)))
		if length > int64(b.limits.MaxStringBytes) {
			return &traversalError{pos: pos, msg: "object key length exceeds configured limit", code: CodeLimit, phase: phase}
		}
		if total > b.limits.MaxKeyBytes-length {
			return &traversalError{pos: pos, msg: "object key byte limit exceeded", code: CodeLimit, phase: phase}
		}
		total += length
	}
	return nil
}

func phaseForTraversal(phase string) DiagnosticPhase {
	switch phase {
	case "parsing":
		return PhaseSyntax
	case "conversion":
		return PhaseConversion
	case "typed decoding":
		return PhaseConversion
	case "canonical encoding":
		return PhaseEncoding
	default:
		return PhaseValidation
	}
}

type converter struct {
	budget *traversalBudget
}

func (m *converter) clone(v *valueRecord) (any, error) {
	if v == nil {
		return nil, nil
	}
	if err := m.budget.enterConversion(v.pos, "conversion"); err != nil {
		return nil, err
	}
	defer m.budget.leave()
	switch v.kind {
	case valueNull:
		return nil, nil
	case valueString:
		return v.stringVal, nil
	case valueNumber:
		return v.numberVal, nil
	case valueBool:
		return v.boolVal, nil
	case valueArray:
		if err := m.budget.preflightConversionCount(v.pos, len(v.array)); err != nil {
			return nil, err
		}
		if err := m.budget.chargeArray(v.pos, len(v.array), PhaseConversion); err != nil {
			return nil, err
		}
		out := make([]any, len(v.array))
		for i, child := range v.array {
			value, err := m.clone(child)
			if err != nil {
				return nil, err
			}
			out[i] = value
		}
		return out, nil
	case valueObject:
		if err := m.budget.preflightConversionCount(v.pos, len(v.objectKeys)); err != nil {
			return nil, err
		}
		if err := m.budget.chargeKeys(v.pos, v.objectKeys, PhaseConversion); err != nil {
			return nil, err
		}
		if err := m.budget.chargeMap(v.pos, len(v.objectKeys), PhaseConversion); err != nil {
			return nil, err
		}
		out := make(map[string]any, len(v.object))
		for _, key := range v.objectKeys {
			child := v.object[key]
			value, err := m.clone(child)
			if err != nil {
				return nil, err
			}
			out[key] = value
		}
		return out, nil
	default:
		return nil, fmt.Errorf("tlps: unsupported internal value kind %d", v.kind)
	}
}

// documentDecoder owns only root-side reflection conversion state. It never
// scans or parses source; all values passed to it come from a published
// Document valueRecord graph.
type documentDecoder struct {
	input        string
	limits       Limits
	budget       *traversalBudget
	converter    *converter
	fieldMapCache map[reflect.Type]map[string]int
	currentPath  string
}

func newDocumentDecoder(input string, limits Limits) *documentDecoder {
	limits = normalizeLimits(limits)
	d := &documentDecoder{
		input:         input,
		limits:        limits,
		budget:        newTraversalBudget(limits),
		fieldMapCache: make(map[reflect.Type]map[string]int),
	}
	d.converter = &converter{budget: d.budget}
	return d
}

func (d *documentDecoder) newDecodeError(pos lexer.Position, format string, args ...any) *decodeError {
	message := fmt.Sprintf(format, args...)
	code, phase := inferDiagnosticMetadata(nil, message)
	return d.newDecodeErrorAt(pos, pointSpan(pos), code, phase, nil, message)
}

func (d *documentDecoder) newDecodeErrorAt(pos lexer.Position, span SourceSpan, code DiagnosticCode, phase DiagnosticPhase, cause error, message string) *decodeError {
	return &decodeError{
		pos:      pos,
		span:     span,
		msg:      message,
		context:  d.extractErrorContext(pos),
		cause:    cause,
		code:     code,
		phase:    phase,
		path:     d.currentPath,
		origin:   "decoder",
		severity: SeverityError,
	}
}

func (d *documentDecoder) newTaggedError(pos lexer.Position, cause error, format string, args ...any) *decodeError {
	message := fmt.Sprintf(format, args...)
	code, phase := inferDiagnosticMetadata(cause, message)
	return d.newDecodeErrorAt(pos, pointSpan(pos), code, phase, cause, message)
}

func (d *documentDecoder) newTaggedErrorAt(pos lexer.Position, span SourceSpan, cause error, code DiagnosticCode, phase DiagnosticPhase, format string, args ...any) *decodeError {
	return d.newDecodeErrorAt(pos, span, code, phase, cause, fmt.Sprintf(format, args...))
}

func (d *documentDecoder) valueTraversalError(fallback lexer.Position, err error) error {
	pos := fallback
	if traversal, ok := err.(*traversalError); ok {
		pos = traversal.pos
		return &decodeError{
			pos:      pos,
			span:     pointSpan(pos),
			msg:      traversal.msg,
			context:  d.extractErrorContext(pos),
			code:     traversal.code,
			phase:    traversal.phase,
			path:     d.currentPath,
			origin:   "decoder",
			severity: SeverityError,
		}
	}
	return d.newDecodeErrorAt(pos, pointSpan(pos), CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, err.Error())
}

func (d *documentDecoder) extractErrorContext(pos lexer.Position) string {
	if d.input == "" || pos.Line < 1 || pos.Column < 1 {
		return ""
	}
	lines := strings.Split(d.input, "\n")
	if pos.Line > len(lines) {
		return ""
	}
	line := strings.TrimSuffix(lines[pos.Line-1], "\r")
	var out bytes.Buffer
	fmt.Fprintf(&out, "  %d | %s\n", pos.Line, line)
	fmt.Fprintf(&out, "      %s^", strings.Repeat(" ", pos.Column-1))
	return out.String()
}

func (d *documentDecoder) setNull(pos lexer.Position, span SourceSpan, rv reflect.Value) error {
	if rv.Kind() == reflect.Pointer || rv.Kind() == reflect.Interface {
		rv.Set(reflect.Zero(rv.Type()))
		return nil
	}
	return d.newDecodeErrorAt(pos, span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch,
		fmt.Sprintf("null cannot be assigned to %s (use pointer type like *%s for nullable fields)", rv.Type(), rv.Type()))
}

func (d *documentDecoder) setGoValue(value *valueRecord, rv reflect.Value) error {
	previousPath := d.currentPath
	if value != nil {
		d.currentPath = value.path
	}
	defer func() { d.currentPath = previousPath }()

	if value == nil || value.kind == valueNull {
		if value != nil {
			if err := d.budget.enterConversion(value.pos, "typed decoding"); err != nil {
				return d.valueTraversalError(value.pos, err)
			}
			d.budget.leave()
		}
		return d.setNull(valuePosition(value), valueSpan(value), rv)
	}

	targetType := rv.Type()
	for targetType.Kind() == reflect.Pointer {
		targetType = targetType.Elem()
	}
	genericInterface := targetType.Kind() == reflect.Interface && targetType.NumMethod() == 0
	if !genericInterface {
		if err := d.budget.preflightConversion(value.pos); err != nil {
			return d.valueTraversalError(value.pos, err)
		}
		if err := d.budget.enterConversion(value.pos, "typed decoding"); err != nil {
			return d.valueTraversalError(value.pos, err)
		}
		defer d.budget.leave()
	}

	for {
		if rv.Kind() == reflect.Pointer {
			if rv.IsNil() {
				rv.Set(reflect.New(rv.Type().Elem()))
			}
			rv = rv.Elem()
			continue
		}
		if rv.Kind() == reflect.Interface {
			if rv.NumMethod() == 0 {
				converted, err := d.converter.clone(value)
				if err != nil {
					return d.valueTraversalError(value.pos, err)
				}
				if converted == nil {
					rv.Set(reflect.Zero(rv.Type()))
				} else {
					rv.Set(reflect.ValueOf(converted))
				}
				return nil
			}
			if rv.IsNil() {
				return d.newDecodeErrorAt(value.pos, value.span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("cannot decode into nil interface %s", rv.Type()))
			}
			rv = rv.Elem()
			continue
		}
		break
	}
	if !rv.CanSet() {
		return d.newDecodeErrorAt(value.pos, value.span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, "cannot set an unexported field")
	}
	switch value.kind {
	case valueString:
		return d.setString(value.pos, value.span, rv, value.stringVal)
	case valueNumber:
		return d.setNumber(value.pos, value.span, rv, value.numberVal)
	case valueBool:
		return d.setBool(value.pos, value.span, rv, value.boolVal)
	case valueArray:
		return d.setSlice(value.pos, value.span, rv, value.array)
	case valueObject:
		return d.setMapValue(value, rv)
	default:
		return d.newDecodeErrorAt(value.pos, value.span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("unsupported value kind %d", value.kind))
	}
}

func valuePosition(value *valueRecord) lexer.Position {
	if value == nil {
		return lexer.Position{}
	}
	return value.pos
}

func valueSpan(value *valueRecord) SourceSpan {
	if value == nil {
		return SourceSpan{}
	}
	return value.span
}

func (d *documentDecoder) setNumber(pos lexer.Position, span SourceSpan, rv reflect.Value, value Number) error {
	if rv.Type() == reflect.TypeOf(Number("")) {
		rv.SetString(string(value))
		return nil
	}
	switch rv.Kind() {
	case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
		parsed, err := value.Int64WithLimits(d.limits)
		if err != nil || rv.OverflowInt(parsed) {
			return d.newDecodeErrorAt(pos, span, CodeNumericRange, PhaseConversion, ErrNumericRange, fmt.Sprintf("number %q does not fit in %s", value, rv.Type()))
		}
		rv.SetInt(parsed)
		return nil
	case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
		parsed, err := value.Uint64WithLimits(d.limits)
		if err != nil || rv.OverflowUint(parsed) {
			return d.newDecodeErrorAt(pos, span, CodeNumericRange, PhaseConversion, ErrNumericRange, fmt.Sprintf("number %q does not fit in %s", value, rv.Type()))
		}
		rv.SetUint(parsed)
		return nil
	case reflect.Float32, reflect.Float64:
		parsed, err := value.Float64WithLimits(d.limits)
		if err != nil || rv.OverflowFloat(parsed) {
			return d.newDecodeErrorAt(pos, span, CodeNumericRange, PhaseConversion, ErrNumericRange, fmt.Sprintf("number %q does not fit in %s", value, rv.Type()))
		}
		if parsed == 0 {
			parsed = 0
		}
		rv.SetFloat(parsed)
		return nil
	default:
		return d.newDecodeErrorAt(pos, span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("number cannot be assigned to %s", rv.Type()))
	}
}

func (d *documentDecoder) setString(pos lexer.Position, span SourceSpan, rv reflect.Value, value string) error {
	if rv.Type() == reflect.TypeOf(Number("")) {
		return d.newDecodeErrorAt(pos, span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("cannot set string into %s", rv.Type()))
	}
	if rv.Kind() == reflect.String {
		rv.SetString(value)
		return nil
	}
	return d.newDecodeErrorAt(pos, span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("cannot set string into %s", rv.Type()))
}

func (d *documentDecoder) setBool(pos lexer.Position, span SourceSpan, rv reflect.Value, value bool) error {
	if rv.Kind() == reflect.Bool {
		rv.SetBool(value)
		return nil
	}
	return d.newDecodeErrorAt(pos, span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("cannot set boolean into %s", rv.Type()))
}

func (d *documentDecoder) setSlice(pos lexer.Position, span SourceSpan, rv reflect.Value, values []*valueRecord) error {
	if rv.Kind() == reflect.Slice {
		return d.setSliceAppend(pos, rv, values)
	}
	if rv.Kind() == reflect.Array {
		return d.setFixedArray(pos, span, rv, values)
	}
	return d.newDecodeErrorAt(pos, span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("cannot set array into %s", rv.Type()))
}

func (d *documentDecoder) setSliceAppend(pos lexer.Position, rv reflect.Value, values []*valueRecord) error {
	if err := d.budget.preflightConversionCount(pos, len(values)); err != nil {
		return d.valueTraversalError(pos, err)
	}
	if err := d.budget.chargeArray(pos, len(values), PhaseConversion); err != nil {
		return d.valueTraversalError(pos, err)
	}
	elemType := rv.Type().Elem()
	slice := reflect.MakeSlice(reflect.SliceOf(elemType), 0, len(values))
	for _, elem := range values {
		if elem != nil && !isGenericInterfaceType(elemType) {
			if err := d.budget.preflightConversion(elem.pos); err != nil {
				return d.valueTraversalError(elem.pos, err)
			}
		}
		elemVal := reflect.New(elemType).Elem()
		if err := d.setGoValue(elem, elemVal); err != nil {
			return err
		}
		slice = reflect.Append(slice, elemVal)
	}
	rv.Set(slice)
	return nil
}

func (d *documentDecoder) setFixedArray(pos lexer.Position, span SourceSpan, rv reflect.Value, values []*valueRecord) error {
	if err := d.budget.preflightConversionCount(pos, len(values)); err != nil {
		return d.valueTraversalError(pos, err)
	}
	if err := d.budget.chargeArray(pos, len(values), PhaseConversion); err != nil {
		return d.valueTraversalError(pos, err)
	}
	elemType := rv.Type().Elem()
	for i, elem := range values {
		if i >= rv.Len() {
			return d.newDecodeErrorAt(pos, span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("array length %d exceeds capacity %d", len(values), rv.Len()))
		}
		if elem != nil && !isGenericInterfaceType(elemType) {
			if err := d.budget.preflightConversion(elem.pos); err != nil {
				return d.valueTraversalError(elem.pos, err)
			}
		}
		elemVal := reflect.New(elemType).Elem()
		if err := d.setGoValue(elem, elemVal); err != nil {
			return err
		}
		rv.Index(i).Set(elemVal)
	}
	return nil
}

func (d *documentDecoder) setMapValue(value *valueRecord, rv reflect.Value) error {
	if rv.Kind() == reflect.Struct {
		return d.mapToStruct(rv, value)
	}
	if rv.Kind() == reflect.Map {
		return d.mapToMap(rv, value)
	}
	return d.newDecodeErrorAt(value.pos, value.span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("cannot set map into %s", rv.Type()))
}

func fieldTagName(field reflect.StructField) string { return field.Tag.Get("tlps") }

func (d *documentDecoder) resolveField(rv reflect.Value, name string) (reflect.Value, bool) {
	rt := rv.Type()
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() {
			continue
		}
		if tag := fieldTagName(field); tag != "" && tag == name {
			value := rv.Field(i)
			if value.CanSet() {
				return value, true
			}
		}
	}
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() || fieldTagName(field) != "" {
			continue
		}
		if field.Name == name || lowerCamelCase(field.Name) == name {
			value := rv.Field(i)
			if value.CanSet() {
				return value, true
			}
		}
	}
	return reflect.Value{}, false
}

func (d *documentDecoder) buildFieldMapFromType(rt reflect.Type) map[string]int {
	if fields, ok := d.fieldMapCache[rt]; ok {
		return fields
	}
	fields := make(map[string]int, rt.NumField())
	buildDirectFieldMap(rt, fields)
	if len(d.fieldMapCache) < maxFieldMapCacheSize {
		d.fieldMapCache[rt] = fields
	}
	return fields
}

func buildDirectFieldMap(rt reflect.Type, fields map[string]int) {
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() {
			continue
		}
		if tag := fieldTagName(field); tag != "" {
			fields[tag] = i
			continue
		}
		addGeneratedField(fields, field.Name, i)
		addGeneratedField(fields, lowerCamelCase(field.Name), i)
	}
}

func addGeneratedField(fields map[string]int, name string, index int) {
	if _, exists := fields[name]; !exists {
		fields[name] = index
	}
}

func (d *documentDecoder) mapToStruct(rv reflect.Value, value *valueRecord) error {
	if err := d.budget.preflightConversionCount(value.pos, len(value.objectKeys)); err != nil {
		return d.valueTraversalError(value.pos, err)
	}
	if err := d.budget.chargeKeys(value.pos, value.objectKeys, PhaseConversion); err != nil {
		return d.valueTraversalError(value.pos, err)
	}
	if err := d.budget.chargeMap(value.pos, len(value.objectKeys), PhaseConversion); err != nil {
		return d.valueTraversalError(value.pos, err)
	}
	rt := rv.Type()
	fieldMap := d.buildFieldMapFromType(rt)
	for _, key := range value.objectKeys {
		child := value.object[key]
		if index, ok := fieldMap[key]; ok {
			field := rv.Field(index)
			if field.CanSet() {
				if err := d.setGoValue(child, field); err != nil {
					return err
				}
			}
			continue
		}
		span := value.keySpan[key]
		if span == (SourceSpan{}) {
			span = pointSpan(value.keyPos[key])
		}
		err := d.newTaggedErrorAt(value.keyPos[key], span, ErrUnknownField, CodeInvalidObjectKey, PhaseConversion, "field '%s' does not exist in %s", key, rt)
		err.path = value.path + "/" + diagnosticPathSegment(key)
		return err
	}
	return nil
}

func (d *documentDecoder) mapToMap(rv reflect.Value, value *valueRecord) error {
	if rv.Type().Key().Kind() != reflect.String {
		return d.newDecodeErrorAt(value.pos, value.span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, "map key type must be string")
	}
	if rv.IsNil() {
		if err := d.budget.preflightConversionCount(value.pos, len(value.objectKeys)); err != nil {
			return d.valueTraversalError(value.pos, err)
		}
		if err := d.budget.chargeKeys(value.pos, value.objectKeys, PhaseConversion); err != nil {
			return d.valueTraversalError(value.pos, err)
		}
		if err := d.budget.chargeMap(value.pos, len(value.objectKeys), PhaseConversion); err != nil {
			return d.valueTraversalError(value.pos, err)
		}
		rv.Set(reflect.MakeMap(rv.Type()))
	} else {
		if err := d.budget.preflightConversionCount(value.pos, len(value.objectKeys)); err != nil {
			return d.valueTraversalError(value.pos, err)
		}
		if err := d.budget.chargeKeys(value.pos, value.objectKeys, PhaseConversion); err != nil {
			return d.valueTraversalError(value.pos, err)
		}
		if err := d.budget.chargeMap(value.pos, len(value.objectKeys), PhaseConversion); err != nil {
			return d.valueTraversalError(value.pos, err)
		}
	}
	elemType := rv.Type().Elem()
	for _, key := range value.objectKeys {
		child := value.object[key]
		mapKey := reflect.ValueOf(key).Convert(rv.Type().Key())
		if elemType.Kind() == reflect.Interface {
			if elemType.NumMethod() != 0 {
				return d.newDecodeErrorAt(child.pos, child.span, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("cannot decode into an interface with methods %s", elemType))
			}
			converted, err := d.converter.clone(child)
			if err != nil {
				return d.valueTraversalError(child.pos, err)
			}
			if converted == nil {
				rv.SetMapIndex(mapKey, reflect.Zero(elemType))
			} else {
				rv.SetMapIndex(mapKey, reflect.ValueOf(converted))
			}
			continue
		}
		mapValue := reflect.New(elemType).Elem()
		if child != nil && !isGenericInterfaceType(elemType) {
			if err := d.budget.preflightConversion(child.pos); err != nil {
				return d.valueTraversalError(child.pos, err)
			}
		}
		if err := d.setGoValue(child, mapValue); err != nil {
			return err
		}
		rv.SetMapIndex(mapKey, mapValue)
	}
	return nil
}

func setMapEntry(d *documentDecoder, rv reflect.Value, key string, value *valueRecord) error {
	mapKey := reflect.ValueOf(key).Convert(rv.Type().Key())
	if rv.Type().Elem().Kind() == reflect.Interface {
		if rv.Type().Elem().NumMethod() != 0 {
			return d.newDecodeErrorAt(valuePosition(value), valueSpan(value), CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, fmt.Sprintf("cannot decode into an interface with methods %s", rv.Type().Elem()))
		}
		converted, err := d.converter.clone(value)
		if err != nil {
			return d.valueTraversalError(valuePosition(value), err)
		}
		if converted == nil {
			rv.SetMapIndex(mapKey, reflect.Zero(rv.Type().Elem()))
		} else {
			rv.SetMapIndex(mapKey, reflect.ValueOf(converted))
		}
		return nil
	}
	if value != nil && !isGenericInterfaceType(rv.Type().Elem()) {
		if err := d.budget.preflightConversion(value.pos); err != nil {
			return d.valueTraversalError(value.pos, err)
		}
	}
	mapValue := reflect.New(rv.Type().Elem()).Elem()
	if err := d.setGoValue(value, mapValue); err != nil {
		return err
	}
	rv.SetMapIndex(mapKey, mapValue)
	return nil
}

func isGenericInterfaceType(typ reflect.Type) bool {
	for typ.Kind() == reflect.Pointer {
		typ = typ.Elem()
	}
	return typ.Kind() == reflect.Interface && typ.NumMethod() == 0
}

func (d *documentDecoder) newConversionError(err error) error {
	if err == nil {
		return nil
	}
	return d.newDecodeErrorAt(lexer.Position{}, SourceSpan{}, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, err.Error())
}

// decodeErrors remains root-only diagnostic aggregation for conversion errors
// that need deterministic ordering and matching causes.
type decodeErrors []decodeError

func (e decodeErrors) Error() string {
	if len(e) == 0 {
		return "no errors"
	}
	if len(e) == 1 {
		return e[0].Error()
	}
	ordered := e.ordered()
	var buf bytes.Buffer
	fmt.Fprintf(&buf, "tlps: %d errors encountered during parsing:\n", len(ordered))
	for i, err := range ordered {
		if i > 0 {
			buf.WriteString("\n")
		}
		fmt.Fprintf(&buf, "  [%d] %s", i+1, err.Error())
	}
	return buf.String()
}

func (e decodeErrors) ordered() []decodeError {
	ordered := append([]decodeError(nil), e...)
	sort.SliceStable(ordered, func(i, j int) bool {
		left, right := ordered[i].Diagnostic(), ordered[j].Diagnostic()
		if left.PrimarySpan.Start.Offset != right.PrimarySpan.Start.Offset {
			return left.PrimarySpan.Start.Offset < right.PrimarySpan.Start.Offset
		}
		if phaseOrder(left.Phase) != phaseOrder(right.Phase) {
			return phaseOrder(left.Phase) < phaseOrder(right.Phase)
		}
		return left.Code < right.Code
	})
	return ordered
}

func phaseOrder(phase DiagnosticPhase) int {
	switch phase {
	case PhaseLexical:
		return 0
	case PhaseSyntax:
		return 1
	case PhaseResolution:
		return 2
	case PhaseInference:
		return 3
	case PhaseValidation:
		return 4
	case PhaseConversion:
		return 5
	case PhaseEncoding:
		return 6
	default:
		return 7
	}
}

func (e decodeErrors) Diagnostics() []Diagnostic {
	ordered := e.ordered()
	result := make([]Diagnostic, len(ordered))
	for i := range ordered {
		result[i] = ordered[i].Diagnostic()
	}
	return result
}

func (e decodeErrors) Unwrap() []error {
	ordered := e.ordered()
	if len(ordered) == 0 {
		return nil
	}
	result := make([]error, len(ordered))
	for i := range ordered {
		result[i] = &ordered[i]
	}
	return result
}

func (d *documentDecoder) allErrors(errs []decodeError) error {
	if len(errs) == 0 {
		return d.newDecodeErrorAt(lexer.Position{}, SourceSpan{}, CodeTypeMismatch, PhaseConversion, ErrTypeMismatch, "unknown conversion error")
	}
	ordered := decodeErrors(errs).ordered()
	if len(ordered) == 1 {
		return &ordered[0]
	}
	return decodeErrors(ordered)
}

func (d *documentDecoder) conversionErrors(err error) error {
	if err == nil {
		return nil
	}
	var diagnostic *decodeError
	if errors.As(err, &diagnostic) {
		return err
	}
	return d.newConversionError(err)
}
