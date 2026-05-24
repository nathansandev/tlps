package tlpconfig

import (
	"fmt"
	"math"
	"reflect"
	"strconv"
	"strings"

	"github.com/nathansandev/tlpconfig/lexer"
	"github.com/nathansandev/tlpconfig/token"
)

// decodeError represents an error during single-pass decoding.
type decodeError struct {
	pos token.Position
	msg string
}

func (e *decodeError) Error() string {
	return fmt.Sprintf("tlpc: %s: %s", e.pos, e.msg)
}

// decoder performs single-pass decoding: tokenize → validate → populate Go value.
// No intermediate AST is built. Tokens are consumed and directly converted
// into the target Go value via reflection.
type decoder struct {
	l            *lexer.Lexer
	curToken     token.Token
	peekToken    token.Token
	errors       []decodeError
	declared     map[string]bool
	parsedConsts map[string]any // Temp storage until we know which const is returned
	returnTarget string         // Which const to return (from "return <name>")
}

// newDecoder creates a single-pass decoder for the given input.
func newDecoder(input string) *decoder {
	l := lexer.New(input)
	d := &decoder{
		l:            l,
		errors:       nil,
		declared:     make(map[string]bool),
		parsedConsts: make(map[string]any),
	}
	d.nextToken()
	d.nextToken()
	return d
}

func (d *decoder) nextToken() {
	d.curToken = d.peekToken
	d.peekToken = d.l.NextToken()
}

func (d *decoder) addError(format string, args ...any) {
	d.errors = append(d.errors, decodeError{
		pos: d.curToken.Position,
		msg: fmt.Sprintf(format, args...),
	})
}

func (d *decoder) peekIs(t token.TokenType) bool {
	return d.peekToken.Type == t
}

func (d *decoder) expectPeek(t token.TokenType) bool {
	if d.peekIs(t) {
		d.nextToken()
		return true
	}
	d.errors = append(d.errors, decodeError{
		pos: d.peekToken.Position,
		msg: fmt.Sprintf("expected %s, got %s", t, d.peekToken.Type),
	})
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

	return &decodeError{
		pos: d.curToken.Position,
		msg: fmt.Sprintf("can only decode to struct or map, got %s", rv.Kind()),
	}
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
			// return <name>
			if err := d.parseReturn(); err != nil {
				return err
			}
		} else {
			d.addError("expected const declaration or return statement, got %s", d.curToken.Type)
			return d.firstError()
		}

		// Skip optional semicolon and advance to next token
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
		if field, ok := resolveField(rv, name); ok {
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
		return &decodeError{
			pos: d.curToken.Position,
			msg: "map key type must be string",
		}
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

// parseConstInto parses a const declaration and populates the matching struct field.
// Returns the const name for map tracking.
func (d *decoder) parseConstInto(rv reflect.Value, fieldMap map[string]int) (string, error) {
	// Expect identifier (const name)
	if !d.expectPeek(token.IDENT) {
		return "", d.firstError()
	}
	name := d.curToken.Literal

	// Duplicate detection (inline validation)
	if d.declared[name] {
		return "", &decodeError{
			pos: d.curToken.Position,
			msg: fmt.Sprintf("duplicate const declaration: %s", name),
		}
	}
	d.declared[name] = true

	// Expect =
	if !d.expectPeek(token.ASSIGN) {
		return "", d.firstError()
	}
	d.nextToken()

	// Find target field
	idx, found := fieldMap[name]
	if !found {
		// Unknown field — skip the value
		_, err := d.parseValue()
		return name, err
	}

	field := rv.Field(idx)
	if !field.CanSet() {
		// Unexported field — skip
		_, err := d.parseValue()
		return name, err
	}

	// Parse value directly into the field
	if err := d.parseValueInto(field); err != nil {
		return "", err
	}

	return name, nil
}

// parseValue parses a literal value and returns it as a native Go value.
// Used for map[string]any and other dynamic targets.
func (d *decoder) parseValue() (any, error) {
	switch d.curToken.Type {
	case token.STRING:
		return d.curToken.Literal, nil
	case token.NUMBER:
		v, err := strconv.ParseFloat(d.curToken.Literal, 64)
		if err != nil {
			return nil, &decodeError{
				pos: d.curToken.Position,
				msg: fmt.Sprintf("could not parse %q as number", d.curToken.Literal),
			}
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
		return nil, &decodeError{
			pos: d.curToken.Position,
			msg: fmt.Sprintf("expected literal value, got %s (%q)", d.curToken.Type, d.curToken.Literal),
		}
	}
}

// parseArrayValue parses an array literal into []any.
func (d *decoder) parseArrayValue() ([]any, error) {
	arr := make([]any, 0, 4)
	d.nextToken() // advance past [

	if d.curToken.Type == token.RBRACK {
		return arr, nil
	}

	val, err := d.parseValue()
	if err != nil {
		return nil, err
	}
	arr = append(arr, val)

	for d.peekIs(token.COMMA) {
		d.nextToken() // comma
		d.nextToken() // next element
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
	d.nextToken() // advance past {

	if d.curToken.Type == token.RBRACE {
		return m, nil
	}

	for {
		if d.curToken.Type != token.IDENT {
			return nil, &decodeError{
				pos: d.curToken.Position,
				msg: fmt.Sprintf("expected object key, got %s", d.curToken.Type),
			}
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
// This is the key optimization: no intermediate representation, direct population.
func (d *decoder) parseValueInto(rv reflect.Value) error {
	// Handle null before unwrapping pointers — null means nil pointer
	if d.curToken.Type == token.NULL {
		rv.Set(reflect.Zero(rv.Type()))
		return nil
	}

	// Unwrap pointers
	for rv.Kind() == reflect.Pointer {
		if rv.IsNil() {
			rv.Set(reflect.New(rv.Type().Elem()))
		}
		rv = rv.Elem()
	}

	// Handle interface{} targets — produce native Go value and set it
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
		return &decodeError{
			pos: d.curToken.Position,
			msg: fmt.Sprintf("expected literal value, got %s (%q)", d.curToken.Type, d.curToken.Literal),
		}
	}
}

func (d *decoder) setString(rv reflect.Value) error {
	if rv.Kind() == reflect.String {
		rv.SetString(d.curToken.Literal)
		return nil
	}
	return &decodeError{
		pos: d.curToken.Position,
		msg: fmt.Sprintf("cannot set string into %s", rv.Type()),
	}
}

func (d *decoder) setNumber(rv reflect.Value) error {
	lit := d.curToken.Literal
	pos := d.curToken.Position

	switch rv.Kind() {
	case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
		v, err := strconv.ParseInt(lit, 10, 64)
		if err != nil {
			// Fallback: try parsing as float (e.g. "1.0" or "1e2") and check range
			f, ferr := strconv.ParseFloat(lit, 64)
			if ferr != nil {
				return &decodeError{pos: pos, msg: fmt.Sprintf("could not parse %q as number", lit)}
			}
			if f > float64(math.MaxInt64) || f < float64(math.MinInt64) || math.IsNaN(f) || math.IsInf(f, 0) {
				return &decodeError{pos: pos, msg: fmt.Sprintf("number %q overflows int", lit)}
			}
			v = int64(f)
		}
		rv.SetInt(v)
		return nil
	case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
		v, err := strconv.ParseUint(lit, 10, 64)
		if err != nil {
			f, ferr := strconv.ParseFloat(lit, 64)
			if ferr != nil {
				return &decodeError{pos: pos, msg: fmt.Sprintf("could not parse %q as number", lit)}
			}
			if f < 0 || f > float64(math.MaxUint64) || math.IsNaN(f) || math.IsInf(f, 0) {
				return &decodeError{pos: pos, msg: fmt.Sprintf("number %q overflows uint", lit)}
			}
			v = uint64(f)
		}
		rv.SetUint(v)
		return nil
	case reflect.Float32, reflect.Float64:
		v, err := strconv.ParseFloat(lit, 64)
		if err != nil {
			return &decodeError{pos: pos, msg: fmt.Sprintf("could not parse %q as number", lit)}
		}
		rv.SetFloat(v)
		return nil
	default:
		return &decodeError{
			pos: d.curToken.Position,
			msg: fmt.Sprintf("cannot set number into %s", rv.Type()),
		}
	}
}

func (d *decoder) setBoolean(rv reflect.Value) error {
	if rv.Kind() == reflect.Bool {
		rv.SetBool(d.curToken.Literal == "true")
		return nil
	}
	return &decodeError{
		pos: d.curToken.Position,
		msg: fmt.Sprintf("cannot set boolean into %s", rv.Type()),
	}
}

// parseArrayInto parses an array directly into a slice/array reflect.Value.
func (d *decoder) parseArrayInto(rv reflect.Value) error {
	switch rv.Kind() {
	case reflect.Slice:
		return d.parseArrayIntoSlice(rv)
	case reflect.Array:
		return d.parseArrayIntoArray(rv)
	default:
		return &decodeError{
			pos: d.curToken.Position,
			msg: fmt.Sprintf("cannot set array into %s", rv.Type()),
		}
	}
}

func (d *decoder) parseArrayIntoSlice(rv reflect.Value) error {
	elemType := rv.Type().Elem()
	slice := reflect.MakeSlice(reflect.SliceOf(elemType), 0, 4)

	d.nextToken() // advance past [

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
		d.nextToken() // comma
		d.nextToken() // next element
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

	d.nextToken() // advance past [

	if d.curToken.Type == token.RBRACK {
		return nil
	}

	i := 0
	if i >= capacity {
		return &decodeError{
			pos: d.curToken.Position,
			msg: fmt.Sprintf("array has %d elements but target array has capacity %d", i+1, capacity),
		}
	}
	elem := reflect.New(elemType).Elem()
	if err := d.parseValueInto(elem); err != nil {
		return err
	}
	rv.Index(i).Set(elem)
	i++

	for d.peekIs(token.COMMA) {
		d.nextToken() // comma
		d.nextToken() // next element
		if i >= capacity {
			return &decodeError{
				pos: d.curToken.Position,
				msg: fmt.Sprintf("array has more than %d elements, exceeding target capacity %d", i+1, capacity),
			}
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
	return &decodeError{
		pos: d.curToken.Position,
		msg: fmt.Sprintf("cannot set object into %s", rv.Type()),
	}
}

func (d *decoder) parseObjectIntoStruct(rv reflect.Value) error {
	rt := rv.Type()
	fieldMap := buildFieldMapFromType(rt)

	d.nextToken() // advance past {

	if d.curToken.Type == token.RBRACE {
		return nil
	}

	for {
		if d.curToken.Type != token.IDENT {
			return &decodeError{
				pos: d.curToken.Position,
				msg: fmt.Sprintf("expected object key, got %s", d.curToken.Type),
			}
		}
		key := d.curToken.Literal

		if !d.expectPeek(token.COLON) {
			return d.firstError()
		}
		d.nextToken()

		// Find field by name or tag
		if idx, ok := fieldMap[key]; ok {
			field := rv.Field(idx)
			if field.CanSet() {
				if err := d.parseValueInto(field); err != nil {
					return err
				}
			} else {
				// Skip value for unexported fields
				if _, err := d.parseValue(); err != nil {
					return err
				}
			}
		} else {
			// Unknown key — skip value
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
		return &decodeError{
			pos: d.curToken.Position,
			msg: "map key must be string",
		}
	}

	d.nextToken() // advance past {

	if d.curToken.Type == token.RBRACE {
		return nil
	}

	for {
		if d.curToken.Type != token.IDENT {
			return &decodeError{
				pos: d.curToken.Position,
				msg: fmt.Sprintf("expected object key, got %s", d.curToken.Type),
			}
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

// firstError returns the first accumulated error, or nil.
func (d *decoder) firstError() error {
	if len(d.errors) == 0 {
		return &decodeError{pos: d.curToken.Position, msg: "unknown parse error"}
	}
	return &d.errors[0]
}

// curPos returns the current token position for error reporting.
func (d *decoder) curPos() token.Position {
	return d.curToken.Position
}

// fieldTagName returns the configuration key name for a struct field.
// Returns the "tlpc" tag value if set, otherwise an empty string.
func fieldTagName(field reflect.StructField) string {
	return field.Tag.Get("tlpc")
}

// resolveField returns the reflect.Value for a named field in a struct,
// navigating through embedded structs as needed. The name is matched against
// the "tlpc" tag first, then the field name (case-insensitive for promoted fields).
// Returns a zero Value if the field is not found or is not settable.
func resolveField(rv reflect.Value, name string) (reflect.Value, bool) {
	rt := rv.Type()

	// Walk all fields including promoted fields from embedded structs
	return resolveFieldWalk(rt, rv, name)
}

// resolveFieldWalk recursively walks struct fields, including embedded ones,
// to find a field matching the given name by tag or field name.
func resolveFieldWalk(rt reflect.Type, rv reflect.Value, name string) (reflect.Value, bool) {
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)

		// Handle embedded structs: recurse into them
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
				if f, ok := resolveFieldWalk(ft, embeddedVal, name); ok {
					return f, true
				}
			}
		}

		if !field.IsExported() {
			continue
		}

		// Check tag match
		if tag := fieldTagName(field); tag == name {
			f := rv.Field(i)
			if f.CanSet() {
				return f, true
			}
		}

		// Check exact field name match
		if field.Name == name {
			f := rv.Field(i)
			if f.CanSet() {
				return f, true
			}
		}

		// Check lower-case match (e.g., "host" matches "Host")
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
// Used by both top-level const decoding and inline object decoding.
// Promoted fields from embedded structs are included automatically.
func buildFieldMapFromType(rt reflect.Type) map[string]int {
	m := make(map[string]int, rt.NumField())
	buildFieldMapRecursive(rt, m)
	return m
}

// buildFieldMapRecursive walks the struct type, including embedded fields,
// and maps key names to their corresponding struct field index.
// For promoted fields from embedded structs, we use reflect.Type.FieldByName
// which returns the correct top-level field index.
func buildFieldMapRecursive(rt reflect.Type, m map[string]int) {
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() {
			continue
		}

		// Handle embedded structs: promote their fields into the map
		if field.Anonymous {
			ft := field.Type
			if ft.Kind() == reflect.Pointer {
				ft = ft.Elem()
			}
			if ft.Kind() == reflect.Struct {
				// Recurse into the embedded struct
				inner := buildFieldMapFromType(ft)
				for key := range inner {
					// Use FieldByName to resolve the promoted field's index
					if sf, ok := rt.FieldByName(ft.Field(inner[key]).Name); ok {
						if len(sf.Index) > 0 {
							m[key] = sf.Index[0]
						}
					}
				}
			}
			continue
		}

		// Tag name (highest priority)
		if tag := fieldTagName(field); tag != "" {
			m[tag] = i
			continue
		}

		// Exact field name
		m[field.Name] = i

		// Also map lower-case conversion of PascalCase names
		lower := strings.ToLower(field.Name)
		if lower != field.Name {
			m[lower] = i
		}
	}
}

// parseConstToMap parses a const declaration and stores it in parsedConsts map.
func (d *decoder) parseConstToMap() error {
	// Expect identifier (const name)
	if !d.expectPeek(token.IDENT) {
		return d.firstError()
	}
	name := d.curToken.Literal

	// Duplicate detection
	if d.declared[name] {
		return &decodeError{
			pos: d.curToken.Position,
			msg: fmt.Sprintf("duplicate const declaration: %s", name),
		}
	}
	d.declared[name] = true

	if !d.expectPeek(token.ASSIGN) {
		return d.firstError()
	}
	d.nextToken()

	// Parse the value as a Go native type
	value, err := d.parseValue()
	if err != nil {
		return err
	}

	d.parsedConsts[name] = value
	return nil
}

// parseReturn parses a return statement: return <name>
func (d *decoder) parseReturn() error {
	// curToken is RETURN
	if !d.expectPeek(token.IDENT) {
		return d.firstError()
	}

	targetName := d.curToken.Literal
	d.returnTarget = targetName
	return nil
}

// applyReturnValueToStruct applies the returned const's value to a struct.
// The const's value must be an object, and its keys populate the struct's fields.
func (d *decoder) applyReturnValueToStruct(rv reflect.Value) error {
	value, exists := d.parsedConsts[d.returnTarget]
	if !exists {
		return &decodeError{
			pos: d.curPos(),
			msg: fmt.Sprintf("return target '%s' not found", d.returnTarget),
		}
	}

	// The return value must be a map[string]any (object literal)
	objValue, ok := value.(map[string]any)
	if !ok {
		return &decodeError{
			pos: d.curPos(),
			msg: fmt.Sprintf("return target '%s' must be an object, got %T", d.returnTarget, value),
		}
	}

	// Populate struct fields from the object's keys
	for key, val := range objValue {
		if field, ok := resolveField(rv, key); ok {
			if err := d.setGoValue(val, field); err != nil {
				return err
			}
		}
	}

	return nil
}

// applyReturnValueToMap applies the returned const's value to a map.
// The const's value becomes the entire map content.
func (d *decoder) applyReturnValueToMap(rv reflect.Value, elemType reflect.Type) error {
	value, exists := d.parsedConsts[d.returnTarget]
	if !exists {
		return &decodeError{
			pos: d.curPos(),
			msg: fmt.Sprintf("return target '%s' not found", d.returnTarget),
		}
	}

	return d.setGoValue(value, rv)
}

// setGoValue sets a Go native value (from parseValue) into a reflect.Value target.
// This is used when applying stored const values to struct/map fields.
func (d *decoder) setGoValue(value any, rv reflect.Value) error {
	// Handle nil before unwrapping pointers — null means nil pointer.
	if value == nil {
		rv.Set(reflect.Zero(rv.Type()))
		return nil
	}

	for rv.Kind() == reflect.Pointer || rv.Kind() == reflect.Interface {
		if rv.IsNil() {
			rv.Set(reflect.New(rv.Type().Elem()))
		}
		rv = rv.Elem()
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
		return &decodeError{
			pos: d.curPos(),
			msg: fmt.Sprintf("unsupported value type: %T", value),
		}
	}
}

func (d *decoder) setStringStored(rv reflect.Value, v string) error {
	if rv.Kind() == reflect.String {
		rv.SetString(v)
		return nil
	}
	return &decodeError{
		pos: d.curPos(),
		msg: fmt.Sprintf("cannot set string into %s", rv.Type()),
	}
}

func (d *decoder) setNumberStored(rv reflect.Value, v float64) error {
	switch rv.Kind() {
	case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
		rv.SetInt(int64(v))
		return nil
	case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
		rv.SetUint(uint64(v))
		return nil
	case reflect.Float32, reflect.Float64:
		rv.SetFloat(v)
		return nil
	default:
		return &decodeError{
			pos: d.curPos(),
			msg: fmt.Sprintf("cannot set number into %s", rv.Type()),
		}
	}
}

func (d *decoder) setBooleanStored(rv reflect.Value, v bool) error {
	if rv.Kind() == reflect.Bool {
		rv.SetBool(v)
		return nil
	}
	return &decodeError{
		pos: d.curPos(),
		msg: fmt.Sprintf("cannot set boolean into %s", rv.Type()),
	}
}

func (d *decoder) setArrayStored(rv reflect.Value, v []any) error {
	if rv.Kind() == reflect.Slice {
		return d.setArraySliceStored(rv, v)
	}
	if rv.Kind() == reflect.Array {
		return d.setArrayArrayStored(rv, v)
	}
	return &decodeError{
		pos: d.curPos(),
		msg: fmt.Sprintf("cannot set array into %s", rv.Type()),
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
			return &decodeError{
				pos: d.curPos(),
				msg: fmt.Sprintf("array length %d exceeds capacity %d", len(v), rv.Len()),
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
	return &decodeError{
		pos: d.curPos(),
		msg: fmt.Sprintf("cannot set object into %s", rv.Type()),
	}
}

func (d *decoder) setObjectStructStored(rv reflect.Value, v map[string]any) error {
	rt := rv.Type()
	fieldMap := buildFieldMapFromType(rt)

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
