package tlpconfig

import (
	"bytes"
	"fmt"
	"math"
	"reflect"
	"strconv"
	"strings"

	"github.com/nathansandev/tlpconfig/lexer"
	"github.com/nathansandev/tlpconfig/token"
)

const maxFieldMapCacheSize = 128

// decodeError represents an error during single-pass decoding.
type decodeError struct {
	pos     token.Position
	msg     string
	context string
}

func (e *decodeError) Error() string {
	if e.context != "" {
		return fmt.Sprintf("tlpc: %s: %s\n\n%s", e.pos, e.msg, e.context)
	}
	return fmt.Sprintf("tlpc: %s: %s", e.pos, e.msg)
}

// decoder performs single-pass decoding: tokenize → validate → populate Go value.
type decoder struct {
	l            *lexer.Lexer
	curToken     token.Token
	peekToken    token.Token
	errors       []decodeError
	declared     map[string]bool
	parsedConsts map[string]any // Temp storage until we know which const is returned
	returnTarget string         // Which const to return (from "return <name>")
	input        string         // Original input for error context
	fieldMapCache map[reflect.Type]map[string]int // Cache for struct field maps
}

// newDecoder creates a single-pass decoder for the given input.
func newDecoder(input string) *decoder {
	l := lexer.New(input)
	d := &decoder{
		l:            l,
		errors:       nil,
		declared:     make(map[string]bool),
		parsedConsts: make(map[string]any),
		input:        input,
		fieldMapCache: make(map[reflect.Type]map[string]int),
	}
	d.nextToken()
	d.nextToken()
	return d
}

func (d *decoder) nextToken() {
	d.curToken = d.peekToken
	d.peekToken = d.l.NextToken()
}

// newDecodeError creates a decodeError with position, message, and extracted context.
func (d *decoder) newDecodeError(pos token.Position, format string, args ...any) *decodeError {
	return &decodeError{
		pos:     pos,
		msg:     fmt.Sprintf(format, args...),
		context: d.extractErrorContext(pos),
	}
}

// extractErrorContext extracts the line and surrounding context for error reporting.
func (d *decoder) extractErrorContext(pos token.Position) string {
	if d.input == "" {
		return ""
	}

	lines := strings.Split(d.input, "\n")
	if pos.Line < 1 || pos.Line > len(lines) {
		return ""
	}

	// Validate column position to prevent panic
	if pos.Column < 1 {
		return ""
	}

	errorLine := lines[pos.Line-1]

	var buf bytes.Buffer
	buf.WriteString(fmt.Sprintf("  %d | %s\n", pos.Line, errorLine))
	buf.WriteString(fmt.Sprintf("      %s^", strings.Repeat(" ", pos.Column-1)))

	return buf.String()
}

func (d *decoder) peekIs(t token.TokenType) bool {
	return d.peekToken.Type == t
}

func (d *decoder) expectPeek(t token.TokenType) bool {
	if d.peekIs(t) {
		d.nextToken()
		return true
	}
	d.errors = append(d.errors, *d.newDecodeError(
		d.peekToken.Position,
		"expected %s, got %s",
		t,
		d.peekToken.Type,
	))
	return false
}

// decode runs the single-pass decode into the target reflect.Value.
func (d *decoder) decode(rv reflect.Value) error {
	rv = rv.Elem()

	if rv.Kind() == reflect.Struct {
		return d.decodeStruct(rv)
	}
	if rv.Kind() == reflect.Map {
		return d.decodeMap(rv)
	}

	return d.newDecodeError(
		d.curToken.Position,
		"can only decode to struct or map, got %s",
		rv.Kind(),
	)
}

// decodeStruct decodes const declarations directly into struct fields.
func (d *decoder) decodeStruct(rv reflect.Value) error {
	// Phase 1: Parse all const declarations and collect values
	for d.curToken.Type != token.EOF {
		if d.curToken.Type == token.CONST {
			if err := d.parseConstToMap(); err != nil {
				return err
			}
		} else if d.curToken.Type == token.RETURN {
			if err := d.parseReturn(); err != nil {
				return err
			}
		} else {
			d.addError("expected const declaration or return statement, got %s", d.curToken.Type)
			return d.firstError()
		}

		if d.peekIs(token.SEMICOLON) {
			d.nextToken()
		}
		d.nextToken()
	}

	if len(d.errors) > 0 {
		return d.firstError()
	}

	// Phase 2: Apply the return value (if any) to the struct
	if d.returnTarget != "" {
		return d.applyReturnValueToStruct(rv)
	}

	// No return statement: populate struct from all const values
	for name, value := range d.parsedConsts {
		if field, ok := d.resolveField(rv, name); ok {
			if err := d.setGoValue(value, field); err != nil {
				return err
			}
		}
	}

	return nil
}

// decodeMap decodes const declarations directly into a map.
func (d *decoder) decodeMap(rv reflect.Value) error {
	if rv.IsNil() {
		rv.Set(reflect.MakeMap(rv.Type()))
	}

	keyType := rv.Type().Key()
	elemType := rv.Type().Elem()

	if keyType.Kind() != reflect.String {
		return d.newDecodeError(d.curToken.Position, "map key type must be string")
	}

	// Phase 1: Parse all const declarations and collect values
	for d.curToken.Type != token.EOF {
		if d.curToken.Type == token.CONST {
			if err := d.parseConstToMap(); err != nil {
				return err
			}
		} else if d.curToken.Type == token.RETURN {
			if err := d.parseReturn(); err != nil {
				return err
			}
		} else {
			d.addError("expected const declaration or return statement, got %s", d.curToken.Type)
			return d.firstError()
		}

		if d.peekIs(token.SEMICOLON) {
			d.nextToken()
		}
		d.nextToken()
	}

	if len(d.errors) > 0 {
		return d.firstError()
	}

	// Phase 2: Apply the return value (if any) to the map
	if d.returnTarget != "" {
		return d.applyReturnValueToMap(rv, elemType)
	}

	// No return statement: populate map from all const values
	for name, value := range d.parsedConsts {
		mapKey := reflect.ValueOf(name)
		if elemType.Kind() == reflect.Interface {
			rv.SetMapIndex(mapKey, reflect.ValueOf(value))
		} else {
			mapVal := reflect.New(elemType).Elem()
			if err := d.setGoValue(value, mapVal); err != nil {
				return err
			}
			rv.SetMapIndex(mapKey, mapVal)
		}
	}

	return nil
}

func (d *decoder) addError(format string, args ...any) {
	d.errors = append(d.errors, *d.newDecodeError(
		d.curToken.Position,
		format,
		args...,
	))
}

// parseValue parses a literal value and returns it as a native Go value.
func (d *decoder) parseValue() (any, error) {
	switch d.curToken.Type {
	case token.STRING:
		return d.curToken.Literal, nil
	case token.NUMBER:
		v, err := strconv.ParseFloat(d.curToken.Literal, 64)
		if err != nil {
			return nil, d.newDecodeError(
				d.curToken.Position,
				"could not parse %q as number",
				d.curToken.Literal,
			)
		}
		return v, nil
	case token.BOOLEAN:
		return d.curToken.Literal == "true", nil
	case token.NULL:
		return nil, nil
	case token.LBRACK:
		return d.parseArrayValue()
	case token.LBRACE:
		return d.parseObjectValue()
	default:
		return nil, d.newDecodeError(
			d.curToken.Position,
			"expected literal value, got %s (%q)",
			d.curToken.Type,
			d.curToken.Literal,
		)
	}
}

// parseArrayValue parses an array literal into []any.
func (d *decoder) parseArrayValue() ([]any, error) {
	arr := make([]any, 0, 4)
	d.nextToken()

	if d.curToken.Type == token.RBRACK {
		return arr, nil
	}

	val, err := d.parseValue()
	if err != nil {
		return nil, err
	}
	arr = append(arr, val)

	for d.peekIs(token.COMMA) {
		d.nextToken()
		d.nextToken()
		val, err := d.parseValue()
		if err != nil {
			return nil, err
		}
		arr = append(arr, val)
	}

	if !d.expectPeek(token.RBRACK) {
		return nil, d.firstError()
	}

	return arr, nil
}

// parseObjectValue parses an object literal into map[string]any.
func (d *decoder) parseObjectValue() (map[string]any, error) {
	m := make(map[string]any, 4)
	d.nextToken()

	if d.curToken.Type == token.RBRACE {
		return m, nil
	}

	for {
		if d.curToken.Type != token.IDENT && d.curToken.Type != token.STRING {
			return nil, d.newDecodeError(
				d.curToken.Position,
				"expected object key, got %s",
				d.curToken.Type,
			)
		}
		key := d.curToken.Literal

		if !d.expectPeek(token.COLON) {
			return nil, d.firstError()
		}
		d.nextToken()

		val, err := d.parseValue()
		if err != nil {
			return nil, err
		}
		m[key] = val

		if d.peekIs(token.RBRACE) {
			d.nextToken()
			break
		}
		if !d.expectPeek(token.COMMA) {
			return nil, d.firstError()
		}
		d.nextToken()
	}

	return m, nil
}

// parseValueInto parses a literal value directly into a reflect.Value target.
func (d *decoder) parseValueInto(rv reflect.Value) error {
	// Handle null before unwrapping pointers — null means nil pointer
	if d.curToken.Type == token.NULL {
		return d.setNull(rv)
	}

	// Unwrap pointers
	for rv.Kind() == reflect.Pointer {
		if rv.IsNil() {
			rv.Set(reflect.New(rv.Type().Elem()))
		}
		rv = rv.Elem()
	}

	// Handle interface{} targets
	if rv.Kind() == reflect.Interface {
		val, err := d.parseValue()
		if err != nil {
			return err
		}
		if val == nil {
			rv.Set(reflect.Zero(rv.Type()))
		} else {
			rv.Set(reflect.ValueOf(val))
		}
		return nil
	}

	switch d.curToken.Type {
	case token.STRING:
		return d.setString(rv)
	case token.NUMBER:
		return d.setNumber(rv)
	case token.BOOLEAN:
		return d.setBoolean(rv)
	case token.LBRACK:
		return d.parseArrayInto(rv)
	case token.LBRACE:
		return d.parseObjectInto(rv)
	default:
		return d.newDecodeError(
			d.curToken.Position,
			"expected literal value, got %s (%q)",
			d.curToken.Type,
			d.curToken.Literal,
		)
	}
}

// setNull sets a null value to the target field.
func (d *decoder) setNull(rv reflect.Value) error {
	// For pointers, set to nil
	if rv.Kind() == reflect.Pointer {
		rv.Set(reflect.Zero(rv.Type()))
		return nil
	}

	// For interfaces, set to zero value
	if rv.Kind() == reflect.Interface {
		rv.Set(reflect.Zero(rv.Type()))
		return nil
	}

	// For other types, null is not allowed
	return d.newDecodeError(
		d.curToken.Position,
		"null cannot be assigned to %s (use pointer type like *%s for nullable fields)",
		rv.Type(), rv.Type(),
	)
}

func (d *decoder) setString(rv reflect.Value) error {
	if rv.Kind() == reflect.String {
		rv.SetString(d.curToken.Literal)
		return nil
	}
	return d.newDecodeError(
		d.curToken.Position,
		"cannot set string into %s",
		rv.Type(),
	)
}

// setNumber sets a TulipScript number (float64) to the target field.
// STRICT: Only float64 fields are accepted for number values.
func (d *decoder) setNumber(rv reflect.Value) error {
	lit := d.curToken.Literal
	pos := d.curToken.Position

	// Parse as float64 (TulipScript 'number' type)
	fval, err := strconv.ParseFloat(lit, 64)
	if err != nil {
		return d.newDecodeError(pos, "could not parse %q as number", lit)
	}

	return d.setFloatToField(fval, lit, rv, pos)
}

// setFloatToField assigns a float64 value to a reflect.Value with strict type checking.
// Only float64 and float32 are accepted to match TulipScript's number type.
// The pos parameter is used for error reporting; use zero Position for stored values (no context).
func (d *decoder) setFloatToField(fval float64, lit string, rv reflect.Value, pos token.Position) error {
	switch rv.Kind() {
	case reflect.Float64:
		rv.SetFloat(fval)
		return nil

	case reflect.Float32:
		rv.SetFloat(fval)
		return nil

	default:
		// For stored values (pos is zero), don't include context
		if pos.Line == 0 && pos.Column == 0 {
			return &decodeError{
				pos:     pos,
				msg:     fmt.Sprintf("TulipScript 'number' type (float64) cannot be assigned to %s; use float64 instead", rv.Type()),
				context: "",
			}
		}
		return d.newDecodeError(
			pos,
			"TulipScript 'number' type (float64) cannot be assigned to %s; use float64 instead",
			rv.Type(),
		)
	}
}

func (d *decoder) setBoolean(rv reflect.Value) error {
	if rv.Kind() == reflect.Bool {
		rv.SetBool(d.curToken.Literal == "true")
		return nil
	}
	return d.newDecodeError(
		d.curToken.Position,
		"cannot set boolean into %s",
		rv.Type(),
	)
}

// parseArrayInto parses an array directly into a slice/array reflect.Value.
func (d *decoder) parseArrayInto(rv reflect.Value) error {
	switch rv.Kind() {
	case reflect.Slice:
		return d.parseArrayIntoSlice(rv)
	case reflect.Array:
		return d.parseArrayIntoArray(rv)
	default:
		return d.newDecodeError(
			d.curToken.Position,
			"cannot set array into %s",
			rv.Type(),
		)
	}
}

func (d *decoder) parseArrayIntoSlice(rv reflect.Value) error {
	elemType := rv.Type().Elem()
	slice := reflect.MakeSlice(reflect.SliceOf(elemType), 0, 4)

	d.nextToken()

	if d.curToken.Type == token.RBRACK {
		rv.Set(slice)
		return nil
	}

	elem := reflect.New(elemType).Elem()
	if err := d.parseValueInto(elem); err != nil {
		return err
	}
	slice = reflect.Append(slice, elem)

	for d.peekIs(token.COMMA) {
		d.nextToken()
		d.nextToken()
		elem := reflect.New(elemType).Elem()
		if err := d.parseValueInto(elem); err != nil {
			return err
		}
		slice = reflect.Append(slice, elem)
	}

	if !d.expectPeek(token.RBRACK) {
		return d.firstError()
	}

	rv.Set(slice)
	return nil
}

func (d *decoder) parseArrayIntoArray(rv reflect.Value) error {
	elemType := rv.Type().Elem()
	capacity := rv.Len()

	d.nextToken()

	if d.curToken.Type == token.RBRACK {
		return nil
	}

	i := 0
	if i >= capacity {
		return d.newDecodeError(
			d.curToken.Position,
			"array has %d elements but target array has capacity %d",
			i+1,
			capacity,
		)
	}
	elem := reflect.New(elemType).Elem()
	if err := d.parseValueInto(elem); err != nil {
		return err
	}
	rv.Index(i).Set(elem)
	i++

	for d.peekIs(token.COMMA) {
		d.nextToken()
		d.nextToken()
		if i >= capacity {
			return d.newDecodeError(
				d.curToken.Position,
				"array has more than %d elements, exceeding target capacity %d",
				i+1,
				capacity,
			)
		}
		elem := reflect.New(elemType).Elem()
		if err := d.parseValueInto(elem); err != nil {
			return err
		}
		rv.Index(i).Set(elem)
		i++
	}

	if !d.expectPeek(token.RBRACK) {
		return d.firstError()
	}

	return nil
}

// parseObjectInto parses an object directly into a struct or map reflect.Value.
func (d *decoder) parseObjectInto(rv reflect.Value) error {
	if rv.Kind() == reflect.Struct {
		return d.parseObjectIntoStruct(rv)
	}
	if rv.Kind() == reflect.Map {
		return d.parseObjectIntoMap(rv)
	}
	return d.newDecodeError(
		d.curToken.Position,
		"cannot set object into %s",
		rv.Type(),
	)
}

func (d *decoder) parseObjectIntoStruct(rv reflect.Value) error {
	rt := rv.Type()
	fieldMap := d.buildFieldMapFromType(rt)

	d.nextToken()

	if d.curToken.Type == token.RBRACE {
		return nil
	}

	for {
		if d.curToken.Type != token.IDENT && d.curToken.Type != token.STRING {
			return d.newDecodeError(
				d.curToken.Position,
				"expected object key, got %s",
				d.curToken.Type,
			)
		}
		key := d.curToken.Literal

		if !d.expectPeek(token.COLON) {
			return d.firstError()
		}
		d.nextToken()

		if idx, ok := fieldMap[key]; ok {
			field := rv.Field(idx)
			if field.CanSet() {
				if err := d.parseValueInto(field); err != nil {
					return err
				}
			} else {
				if _, err := d.parseValue(); err != nil {
					return err
				}
			}
		} else {
			if _, err := d.parseValue(); err != nil {
				return err
			}
		}

		if d.peekIs(token.RBRACE) {
			d.nextToken()
			break
		}
		if !d.expectPeek(token.COMMA) {
			return d.firstError()
		}
		d.nextToken()
	}

	return nil
}

func (d *decoder) parseObjectIntoMap(rv reflect.Value) error {
	if rv.IsNil() {
		rv.Set(reflect.MakeMap(rv.Type()))
	}

	keyType := rv.Type().Key()
	elemType := rv.Type().Elem()

	if keyType.Kind() != reflect.String {
		return d.newDecodeError(d.curToken.Position, "map key must be string")
	}

	d.nextToken()

	if d.curToken.Type == token.RBRACE {
		return nil
	}

	for {
		if d.curToken.Type != token.IDENT && d.curToken.Type != token.STRING {
			return d.newDecodeError(
				d.curToken.Position,
				"expected object key, got %s",
				d.curToken.Type,
			)
		}
		key := d.curToken.Literal

		if !d.expectPeek(token.COLON) {
			return d.firstError()
		}
		d.nextToken()

		mapKey := reflect.ValueOf(key)

		if elemType.Kind() == reflect.Interface {
			val, err := d.parseValue()
			if err != nil {
				return err
			}
			if val == nil {
				rv.SetMapIndex(mapKey, reflect.Zero(elemType))
			} else {
				rv.SetMapIndex(mapKey, reflect.ValueOf(val))
			}
		} else {
			mapVal := reflect.New(elemType).Elem()
			if err := d.parseValueInto(mapVal); err != nil {
				return err
			}
			rv.SetMapIndex(mapKey, mapVal)
		}

		if d.peekIs(token.RBRACE) {
			d.nextToken()
			break
		}
		if !d.expectPeek(token.COMMA) {
			return d.firstError()
		}
		d.nextToken()
	}

	return nil
}

// decodeErrors represents multiple decode errors.
type decodeErrors []decodeError

func (e decodeErrors) Error() string {
	if len(e) == 0 {
		return "no errors"
	}
	if len(e) == 1 {
		return e[0].Error()
	}

	var buf bytes.Buffer
	buf.WriteString(fmt.Sprintf("tlpc: %d errors encountered during parsing:\n", len(e)))
	for i, err := range e {
		if i > 0 {
			buf.WriteString("\n")
		}
		buf.WriteString(fmt.Sprintf("  [%d] %s", i+1, err.Error()))
	}
	return buf.String()
}

// firstError returns the first accumulated error, or nil.
func (d *decoder) firstError() error {
	return d.allErrors()
}

// allErrors returns all accumulated errors as a single error.
func (d *decoder) allErrors() error {
	if len(d.errors) == 0 {
		return d.newDecodeError(d.curToken.Position, "unknown parse error")
	}
	if len(d.errors) == 1 {
		return &d.errors[0]
	}
	return decodeErrors(d.errors)
}

// curPos returns the current token position for error reporting.
func (d *decoder) curPos() token.Position {
	return d.curToken.Position
}

// fieldTagName returns the configuration key name for a struct field.
func fieldTagName(field reflect.StructField) string {
	return field.Tag.Get("tlpc")
}

// resolveField returns the reflect.Value for a named field in a struct.
func (d *decoder) resolveField(rv reflect.Value, name string) (reflect.Value, bool) {
	rt := rv.Type()
	return d.resolveFieldWalk(rt, rv, name)
}

// resolveFieldWalk recursively walks struct fields to find a matching field.
func (d *decoder) resolveFieldWalk(rt reflect.Type, rv reflect.Value, name string) (reflect.Value, bool) {
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)

		if field.Anonymous && field.IsExported() {
			ft := field.Type
			if ft.Kind() == reflect.Pointer {
				ft = ft.Elem()
			}
			if ft.Kind() == reflect.Struct {
				embeddedVal := rv.Field(i)
				if embeddedVal.Kind() == reflect.Pointer {
					if embeddedVal.IsNil() {
						embeddedVal.Set(reflect.New(embeddedVal.Type().Elem()))
					}
					embeddedVal = embeddedVal.Elem()
				}
				if f, ok := d.resolveFieldWalk(ft, embeddedVal, name); ok {
					return f, true
				}
			}
		}

		if !field.IsExported() {
			continue
		}

		if tag := fieldTagName(field); tag == name {
			f := rv.Field(i)
			if f.CanSet() {
				return f, true
			}
		}

		if field.Name == name {
			f := rv.Field(i)
			if f.CanSet() {
				return f, true
			}
		}

		if strings.ToLower(field.Name) == name {
			f := rv.Field(i)
			if f.CanSet() {
				return f, true
			}
		}
	}

	return reflect.Value{}, false
}

// buildFieldMapFromType builds a map from key name → struct field index.
func (d *decoder) buildFieldMapFromType(rt reflect.Type) map[string]int {
	if m, ok := d.fieldMapCache[rt]; ok {
		return m
	}

	m := make(map[string]int, rt.NumField())
	d.buildFieldMapRecursive(rt, m)

	// Prevent unbounded cache growth in long-running processes
	if len(d.fieldMapCache) < maxFieldMapCacheSize {
		d.fieldMapCache[rt] = m
	}

	return m
}

// buildFieldMapFromTypeUncached builds a field map without caching.
func buildFieldMapFromTypeUncached(rt reflect.Type) map[string]int {
	m := make(map[string]int, rt.NumField())
	buildFieldMapRecursiveUncached(rt, m)
	return m
}

// buildFieldMapRecursiveUncached walks the struct type without decoder context.
func buildFieldMapRecursiveUncached(rt reflect.Type, m map[string]int) {
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() {
			continue
		}

		if field.Anonymous {
			ft := field.Type
			if ft.Kind() == reflect.Pointer {
				ft = ft.Elem()
			}
			if ft.Kind() == reflect.Struct {
				inner := buildFieldMapFromTypeUncached(ft)
				for key := range inner {
					if sf, ok := rt.FieldByName(ft.Field(inner[key]).Name); ok {
						if len(sf.Index) > 0 {
							m[key] = sf.Index[0]
						}
					}
				}
			}
			continue
		}

		if tag := fieldTagName(field); tag != "" {
			m[tag] = i
			continue
		}

		m[field.Name] = i
		lower := strings.ToLower(field.Name)
		if lower != field.Name {
			m[lower] = i
		}
	}
}

// buildFieldMapRecursive walks the struct type and maps key names to field indices.
func (d *decoder) buildFieldMapRecursive(rt reflect.Type, m map[string]int) {
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() {
			continue
		}

		if field.Anonymous {
			ft := field.Type
			if ft.Kind() == reflect.Pointer {
				ft = ft.Elem()
			}
			if ft.Kind() == reflect.Struct {
				inner := buildFieldMapFromTypeUncached(ft)
				for key := range inner {
					if sf, ok := rt.FieldByName(ft.Field(inner[key]).Name); ok {
						if len(sf.Index) > 0 {
							m[key] = sf.Index[0]
						}
					}
				}
			}
			continue
		}

		if tag := fieldTagName(field); tag != "" {
			m[tag] = i
			continue
		}

		m[field.Name] = i
		lower := strings.ToLower(field.Name)
		if lower != field.Name {
			m[lower] = i
		}
	}
}

// parseConstToMap parses a const declaration and stores it in parsedConsts map.
func (d *decoder) parseConstToMap() error {
	if !d.expectPeek(token.IDENT) {
		return d.firstError()
	}
	name := d.curToken.Literal

	if d.declared[name] {
		return d.newDecodeError(
			d.curToken.Position,
			"duplicate const declaration: %s",
			name,
		)
	}
	d.declared[name] = true

	if !d.expectPeek(token.ASSIGN) {
		return d.firstError()
	}
	d.nextToken()

	value, err := d.parseValue()
	if err != nil {
		return err
	}

	d.parsedConsts[name] = value
	return nil
}

// parseReturn parses a return statement: return <name>
func (d *decoder) parseReturn() error {
	if !d.expectPeek(token.IDENT) {
		return d.firstError()
	}

	targetName := d.curToken.Literal
	d.returnTarget = targetName
	return nil
}

// applyReturnValueToStruct applies the returned const's value to a struct.
func (d *decoder) applyReturnValueToStruct(rv reflect.Value) error {
	value, exists := d.parsedConsts[d.returnTarget]
	if !exists {
		return d.newDecodeError(
			d.curPos(),
			"return target '%s' not found",
			d.returnTarget,
		)
	}

	objValue, ok := value.(map[string]any)
	if !ok {
		return d.newDecodeError(
			d.curPos(),
			"return target '%s' must be an object, got %T",
			d.returnTarget,
			value,
		)
	}

	for key, val := range objValue {
		if field, ok := d.resolveField(rv, key); ok {
			if err := d.setGoValue(val, field); err != nil {
				return err
			}
		}
	}

	return nil
}

// applyReturnValueToMap applies the returned const's value to a map.
func (d *decoder) applyReturnValueToMap(rv reflect.Value, elemType reflect.Type) error {
	value, exists := d.parsedConsts[d.returnTarget]
	if !exists {
		return d.newDecodeError(
			d.curPos(),
			"return target '%s' not found",
			d.returnTarget,
		)
	}

	return d.setGoValue(value, rv)
}

// setGoValue sets a Go native value into a reflect.Value target.
func (d *decoder) setGoValue(value any, rv reflect.Value) error {
	if value == nil {
		return d.setNull(rv)
	}

	for rv.Kind() == reflect.Pointer || rv.Kind() == reflect.Interface {
		if rv.IsNil() {
			rv.Set(reflect.New(rv.Type().Elem()))
		}
		rv = rv.Elem()

		// After unwrapping, ensure the value is settable
		if !rv.CanSet() {
			return d.newDecodeError(
				d.curPos(),
				"cannot set value into unexported field",
			)
		}
	}

	switch v := value.(type) {
	case string:
		return d.setStringStored(rv, v)
	case float64:
		return d.setNumberStored(rv, v)
	case bool:
		return d.setBooleanStored(rv, v)
	case []any:
		return d.setArrayStored(rv, v)
	case map[string]any:
		return d.setObjectStored(rv, v)
	default:
		return d.newDecodeError(
			d.curPos(),
			"unsupported value type: %T",
			value,
		)
	}
}

func (d *decoder) setStringStored(rv reflect.Value, v string) error {
	if rv.Kind() == reflect.String {
		rv.SetString(v)
		return nil
	}
	// For stored values, we don't have the original token position,
	// so create an error without context
	return &decodeError{
		pos:     d.curPos(),
		msg:     fmt.Sprintf("cannot set string into %s", rv.Type()),
		context: "", // No context for stored value errors
	}
}

func (d *decoder) setNumberStored(rv reflect.Value, v float64) error {
	lit := formatFloat(v)
	// Use zero position for stored values (no error context)
	return d.setFloatToField(v, lit, rv, token.Position{})
}

func formatFloat(v float64) string {
	if v == math.Trunc(v) && !math.IsInf(v, 0) {
		return strconv.FormatInt(int64(v), 10)
	}
	return strconv.FormatFloat(v, 'f', -1, 64)
}

func (d *decoder) setBooleanStored(rv reflect.Value, v bool) error {
	if rv.Kind() == reflect.Bool {
		rv.SetBool(v)
		return nil
	}
	// For stored values, don't include context
	return &decodeError{
		pos:     d.curPos(),
		msg:     fmt.Sprintf("cannot set boolean into %s", rv.Type()),
		context: "",
	}
}

func (d *decoder) setArrayStored(rv reflect.Value, v []any) error {
	if rv.Kind() == reflect.Slice {
		return d.setArraySliceStored(rv, v)
	}
	if rv.Kind() == reflect.Array {
		return d.setArrayArrayStored(rv, v)
	}
	// For stored values, don't include context
	return &decodeError{
		pos:     d.curPos(),
		msg:     fmt.Sprintf("cannot set array into %s", rv.Type()),
		context: "",
	}
}

func (d *decoder) setArraySliceStored(rv reflect.Value, v []any) error {
	elemType := rv.Type().Elem()
	slice := reflect.MakeSlice(reflect.SliceOf(elemType), 0, len(v))

	for _, elem := range v {
		elemVal := reflect.New(elemType).Elem()
		if err := d.setGoValue(elem, elemVal); err != nil {
			return err
		}
		slice = reflect.Append(slice, elemVal)
	}

	rv.Set(slice)
	return nil
}

func (d *decoder) setArrayArrayStored(rv reflect.Value, v []any) error {
	elemType := rv.Type().Elem()

	for i, elem := range v {
		if i >= rv.Len() {
			// For stored values, don't include context
			return &decodeError{
				pos:     d.curPos(),
				msg:     fmt.Sprintf("array length %d exceeds capacity %d", len(v), rv.Len()),
				context: "",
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

func (d *decoder) setObjectStored(rv reflect.Value, v map[string]any) error {
	if rv.Kind() == reflect.Struct {
		return d.setObjectStructStored(rv, v)
	}
	if rv.Kind() == reflect.Map {
		return d.setObjectMapStored(rv, v)
	}
	// For stored values, don't include context
	return &decodeError{
		pos:     d.curPos(),
		msg:     fmt.Sprintf("cannot set object into %s", rv.Type()),
		context: "",
	}
}

func (d *decoder) setObjectStructStored(rv reflect.Value, v map[string]any) error {
	rt := rv.Type()
	fieldMap := d.buildFieldMapFromType(rt)

	for key, val := range v {
		if idx, ok := fieldMap[key]; ok {
			field := rv.Field(idx)
			if field.CanSet() {
				if err := d.setGoValue(val, field); err != nil {
					return err
				}
			}
		}
	}

	return nil
}

func (d *decoder) setObjectMapStored(rv reflect.Value, v map[string]any) error {
	if rv.IsNil() {
		rv.Set(reflect.MakeMap(rv.Type()))
	}

	elemType := rv.Type().Elem()

	for key, val := range v {
		mapKey := reflect.ValueOf(key)

		if elemType.Kind() == reflect.Interface {
			if val == nil {
				rv.SetMapIndex(mapKey, reflect.Zero(elemType))
			} else {
				rv.SetMapIndex(mapKey, reflect.ValueOf(val))
			}
		} else {
			mapVal := reflect.New(elemType).Elem()
			if err := d.setGoValue(val, mapVal); err != nil {
				return err
			}
			rv.SetMapIndex(mapKey, mapVal)
		}
	}

	return nil
}
