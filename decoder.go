package tlps

import (
	"bytes"
	"fmt"
	"math"
	"reflect"
	"strconv"
	"strings"

	"github.com/nathansandev/tlps/lexer"
	"github.com/nathansandev/tlps/token"
)

const maxFieldMapCacheSize = 128

// structDefinition holds the schema of a user-defined struct.
type structDefinition struct {
	name     string         // Struct name (e.g., "Weapon")
	defaults map[string]any // Default values per field
}

// structRegistry tracks all struct definitions declared in a single tlps file.
type structRegistry struct {
	definitions map[string]*structDefinition
}

// newStructRegistry creates an empty struct registry.
func newStructRegistry() *structRegistry {
	return &structRegistry{
		definitions: make(map[string]*structDefinition),
	}
}

// lookup returns the struct definition for the given name, or nil if not found.
func (r *structRegistry) lookup(name string) *structDefinition {
	if r == nil {
		return nil
	}
	return r.definitions[name]
}

// add stores a new struct definition in the registry.
func (r *structRegistry) add(def *structDefinition) {
	r.definitions[def.name] = def
}

// hasField returns true if the named struct has a field with the given name.
func (d *structDefinition) hasField(name string) bool {
	_, ok := d.defaults[name]
	return ok
}

// cloneValue returns a deep copy of the value for complex types ([]any and
// map[string]any) so that distinct struct instantiations don't share
// mutable backing storage. Scalars and nil are returned as-is.
func cloneValue(v any) any {
	switch val := v.(type) {
	case []any:
		out := make([]any, len(val))
		for i, elem := range val {
			out[i] = cloneValue(elem)
		}
		return out
	case map[string]any:
		out := make(map[string]any, len(val))
		for k, elem := range val {
			out[k] = cloneValue(elem)
		}
		return out
	default:
		return v
	}
}

// decodeError represents an error during single-pass decoding.
type decodeError struct {
	pos     token.Position
	msg     string
	context string
	// sentinel, when non-nil, lets callers identify the error category
	// via errors.Is (e.g., errors.Is(err, ErrUnknownField)).
	sentinel error
}

func (e *decodeError) Error() string {
	if e.context != "" {
		return fmt.Sprintf("tlps: %s: %s\n\n%s", e.pos, e.msg, e.context)
	}
	return fmt.Sprintf("tlps: %s: %s", e.pos, e.msg)
}

// Unwrap exposes the sentinel so errors.Is can match it.
func (e *decodeError) Unwrap() error {
	return e.sentinel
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
	structDefs   *structRegistry                   // User-defined struct schemas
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
		structDefs:   newStructRegistry(),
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

// newTaggedError creates a decodeError bound to a sentinel so callers can
// identify the error category with errors.Is. The human-readable format
// string and the surrounding context line are preserved exactly as in
// newDecodeError.
func (d *decoder) newTaggedError(pos token.Position, sentinel error, format string, args ...any) *decodeError {
	return &decodeError{
		pos:      pos,
		msg:      fmt.Sprintf(format, args...),
		context:  d.extractErrorContext(pos),
		sentinel: sentinel,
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
	fmt.Fprintf(&buf, "  %d | %s\n", pos.Line, errorLine)
	fmt.Fprintf(&buf, "      %s^", strings.Repeat(" ", pos.Column-1))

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
	// Single pass: structs and consts are processed in source order.
	// Structs must be defined before they are instantiated.
	for d.curToken.Type != token.EOF {
		switch d.curToken.Type {
		case token.CONST:
			if err := d.parseConstToMap(); err != nil {
				return err
			}
		case token.STRUCT:
			if err := d.parseStructDefinition(); err != nil {
				return err
			}
		case token.RETURN:
			if err := d.parseReturn(); err != nil {
				return err
			}
		default:
			d.addError("expected const declaration, struct definition, or return statement, got %s", d.curToken.Type)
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

	// Single pass: structs and consts are processed in source order.
	for d.curToken.Type != token.EOF {
		switch d.curToken.Type {
		case token.CONST:
			if err := d.parseConstToMap(); err != nil {
				return err
			}
		case token.STRUCT:
			if err := d.parseStructDefinition(); err != nil {
				return err
			}
		case token.RETURN:
			if err := d.parseReturn(); err != nil {
				return err
			}
		default:
			d.addError("expected const declaration, struct definition, or return statement, got %s", d.curToken.Type)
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
	// Detect struct instantiation first: StructName{...}
	// This must be checked before map parsing so the schema is enforced.
	if structName := d.detectStructInstantiation(); structName != "" {
		return d.parseStructInstantiation(structName)
	}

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
	case token.IDENT:
		// If an IDENT is followed by '{' the user likely tried to
		// instantiate an unknown struct. Surface a clearer error.
		if d.peekIs(token.LBRACE) {
			return nil, d.newTaggedError(
				d.curToken.Position,
				ErrUnknownStruct,
				"unknown struct type '%s' (no struct definition found)",
				d.curToken.Literal,
			)
		}
		return nil, d.newDecodeError(
			d.curToken.Position,
			"expected literal value, got %s (%q)",
			d.curToken.Type,
			d.curToken.Literal,
		)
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

// parseObjectValue parses a map literal into map[string]any.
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
				"expected map key, got %s",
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
	fmt.Fprintf(&buf, "tlps: %d errors encountered during parsing:\n", len(e))
	for i, err := range e {
		if i > 0 {
			buf.WriteString("\n")
		}
		fmt.Fprintf(&buf, "  [%d] %s", i+1, err.Error())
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
	return field.Tag.Get("tlps")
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

// detectStructInstantiation checks whether the current token starts a
// struct instantiation (e.g., Weapon{...}). It returns the struct name when
// the pattern is recognized, otherwise an empty string. Whitespace and
// newlines between the identifier and '{' are tolerated.
func (d *decoder) detectStructInstantiation() string {
	if d.curToken.Type != token.IDENT {
		return ""
	}

	structName := d.curToken.Literal

	// Must be a known struct type
	if d.structDefs.lookup(structName) == nil {
		return ""
	}

	// The token immediately after the identifier must be '{'
	if !d.peekIs(token.LBRACE) {
		return ""
	}

	return structName
}

// parseStructInstantiation parses: StructName{field = value, field = value}
// The current token must be the struct name IDENT. On success, the returned
// map contains the struct defaults merged with the user-provided overrides.
func (d *decoder) parseStructInstantiation(structName string) (map[string]any, error) {
	def := d.structDefs.lookup(structName)
	if def == nil {
		return nil, d.newTaggedError(
			d.curToken.Position,
			ErrUnknownStruct,
			"unknown struct type '%s'",
			structName,
		)
	}

	// Consume '{'
	if !d.expectPeek(token.LBRACE) {
		return nil, d.firstError()
	}
	// Move into the body
	d.nextToken()

	// Start with the struct's defaults; user overrides merge on top.
	// Defaults are deep-copied so two instantiations don't share the
	// same backing slice/map (which would let one mutate the other).
	result := make(map[string]any, len(def.defaults))
	for k, v := range def.defaults {
		result[k] = cloneValue(v)
	}

	// Empty instantiation: StructName{}
	if d.curToken.Type == token.RBRACE {
		return result, nil
	}

	// Parse field overrides
	for {
		// Expect field name
		if d.curToken.Type != token.IDENT {
			return nil, d.newDecodeError(
				d.curToken.Position,
				"expected field name in struct instantiation, got %s",
				d.curToken.Type,
			)
		}
		fieldName := d.curToken.Literal

		// Validate the field is defined in the struct schema
		if !def.hasField(fieldName) {
			return nil, d.newTaggedError(
				d.curToken.Position,
				ErrUnknownField,
				"field '%s' not defined in struct '%s'",
				fieldName,
				structName,
			)
		}

		// Expect '='
		if !d.expectPeek(token.ASSIGN) {
			return nil, d.firstError()
		}
		d.nextToken() // move past '='

		// Parse the field value (recursively supports nested struct
		// instantiation, arrays, maps, and literals)
		value, err := d.parseValue()
		if err != nil {
			return nil, err
		}

		result[fieldName] = value

		// Expect ',' (continuation) or '}' (end)
		if d.peekIs(token.RBRACE) {
			d.nextToken() // move to '}'
			break
		}
		if !d.expectPeek(token.COMMA) {
			return nil, d.firstError()
		}
		d.nextToken() // move past ',' to the next field or '}'

		// Allow trailing comma
		if d.curToken.Type == token.RBRACE {
			break
		}
	}

	return result, nil
}

// parseStructDefinition parses a struct definition of the form:
//
//	struct Name { field = default; field = default }
//
// The current token must be the STRUCT keyword (caller guarantees this via
// the dispatch switch in decodeStruct/decodeMap). On success, the definition
// is stored in d.structDefs.
func (d *decoder) parseStructDefinition() error {
	// Expect struct name (IDENT)
	if !d.expectPeek(token.IDENT) {
		return d.firstError()
	}
	structName := d.curToken.Literal

	// Reject duplicate struct definitions. The decoder is single-pass:
	// the first definition seen wins; any subsequent definition with
	// the same name is reported as a duplicate.
	if d.structDefs.lookup(structName) != nil {
		return d.newTaggedError(
			d.curToken.Position,
			ErrDuplicateStructDefinition,
			"duplicate struct definition: '%s'",
			structName,
		)
	}

	// Check for conflict with an existing const
	if d.declared[structName] {
		return d.newTaggedError(
			d.curToken.Position,
			ErrStructConstConflict,
			"struct name '%s' conflicts with existing const",
			structName,
		)
	}

	// Expect '{'
	if !d.expectPeek(token.LBRACE) {
		return d.firstError()
	}
	// Move into the body (current token = first token after '{')
	d.nextToken()

	def := &structDefinition{
		name:     structName,
		defaults: make(map[string]any),
	}

	// Empty struct body: { }
	if d.curToken.Type == token.RBRACE {
		d.structDefs.add(def)
		// Mark struct name as reserved so a const can't reuse it later
		d.declared[structName] = true
		return nil
	}

	// Parse field definitions
	for d.curToken.Type != token.RBRACE {
		// Expect field name
		if d.curToken.Type != token.IDENT {
			return d.newDecodeError(
				d.curToken.Position,
				"expected field name in struct definition, got %s",
				d.curToken.Type,
			)
		}
		fieldName := d.curToken.Literal

		// Check for duplicate field name
		if def.hasField(fieldName) {
			return d.newTaggedError(
				d.curToken.Position,
				ErrDuplicateField,
				"duplicate field '%s' in struct '%s'",
				fieldName,
				structName,
			)
		}

		// Expect '='
		if !d.expectPeek(token.ASSIGN) {
			return d.firstError()
		}
		d.nextToken() // move past '=' into the default value

		// Parse default value (any literal: string, number, bool, null,
		// array, object, or nested struct instantiation)
		defaultValue, err := d.parseValue()
		if err != nil {
			return err
		}

		def.defaults[fieldName] = defaultValue

		// Expect ';' (continuation) or '}' (end of definition)
		if d.peekIs(token.SEMICOLON) {
			d.nextToken() // move to ';'
			d.nextToken() // move past ';' to next field or '}'
		} else if d.peekIs(token.RBRACE) {
			d.nextToken() // move to '}'
			break
		} else {
			return d.newDecodeError(
				d.curToken.Position,
				"expected ';' or '}' after struct field, got %s",
				d.peekToken.Type,
			)
		}
	}

	// Register the definition
	d.structDefs.add(def)
	// Mark struct name as reserved so a const can't reuse it later
	d.declared[structName] = true
	return nil
}

// parseConstToMap parses a const declaration and stores it in parsedConsts map.
func (d *decoder) parseConstToMap() error {
	if !d.expectPeek(token.IDENT) {
		return d.firstError()
	}
	name := d.curToken.Literal

	// If a struct with this name was declared earlier, surface a
	// name-conflict error rather than the generic "duplicate" message.
	if d.structDefs.lookup(name) != nil {
		return d.newTaggedError(
			d.curToken.Position,
			ErrStructConstConflict,
			"const name '%s' conflicts with existing struct definition",
			name,
		)
	}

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

	mapVal, ok := value.(map[string]any)
	if !ok {
		return d.newDecodeError(
			d.curPos(),
			"return target '%s' must be a map, got %T",
			d.returnTarget,
			value,
		)
	}

	for key, val := range mapVal {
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
		msg:     fmt.Sprintf("cannot set map into %s", rv.Type()),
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
