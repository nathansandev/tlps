// Package tlps parses and encodes the data-only TLPS document format.
//
// It implements the data-only TLPS syntax without requiring a language runtime.
//
// Every document has an implicit root containing all top-level const values.
// The optional final default declaration selects only the convenience value
// used by DecodeDefault; it never replaces or hides the root.
//
//	Unmarshal(data []byte, v any) error
//	Marshal(v any) ([]byte, error)
//
// # Type System
//
// TLPS has strict type rules:
//
//   - number: Number preserves source spelling; typed integer and float fields are supported
//   - string: Go string or *string (for nullable)
//   - bool:   Go bool or *bool (for nullable)
//   - null:   Assigned to pointer fields (*string, *float64, *bool, etc.)
//
// Type Mappings:
//
//	TLPS             Go Struct Field
//	-------------     ----------------
//	number        →   Number, integer, float64, or float32
//	string        →   string or *string (nullable)
//	bool          →   bool or *bool (nullable)
//	null          →   *T (pointer) or interface{}
//	[]            →   []T or []*T
//	{}            →   struct or map[string]any
//
// # Supported Syntax
//
// Only data declarations are allowed:
//
//	const port = 8080;
//	const enabled = true;
//	const name = "service";
//	const hosts = ["localhost", "127.0.0.1"];
//	const server = { host: "localhost", port: 8080 };
//
// Executable code (functions, imports, expressions) is rejected.
//
// # Document Model
//
//	const defaults = { host: "0.0.0.0", port: 80 };
//	const production = { host: "example.com", port: 443, tls: true };
//	default production;
//
// Decode reads the complete root. DecodeNamed reads one named child and
// DecodeDefault reads the child selected by default. Names are exact and
// source order is preserved. References may point only to earlier consts.
//
// # Optional/Nullable Types
//
// Use pointer types to represent nullable fields:
//
//	type Config struct {
//	    Name     *string  `tlps:"name"`      // null → nil
//	    Port     *float64 `tlps:"port"`      // null → nil
//	    Enabled  *bool    `tlps:"enabled"`   // null → nil
//	    Required  string  `tlps:"required"`  // null → error
//	}
//
// In config files:
//
//	const name = null;        // Decodes to nil pointer
//	const port = 8080;        // Decodes to &float64{8080}
//	const enabled = null;     // Decodes to nil pointer
//
// # Error Reporting
//
// All errors include source context with line/column and caret marker:
//
//	const port = "not a number";
//	tlps: 1:12: cannot set string into float64
//
//	   1 | const port = "not a number";
//	                 ^
package tlps

import (
	"bytes"
	"fmt"
	"io"
	"math"
	"reflect"
	"sort"
	"strconv"
	"strings"
	"unicode"

	"github.com/nathansandev/tlps/go/lexer"
	"github.com/nathansandev/tlps/go/token"
)

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

// Unmarshal parses .tlps schema data and stores the result in the value
// pointed to by v. The value must be a non-nil pointer to a struct or map.
//
// Struct fields are matched by const declaration name using the "tlps" struct tag
// or by converting the field name to lowerCamelCase.
// Anonymous fields are matched as direct named fields and are not promoted.
//
//	var config struct {
//	    Host string `tlps:"host"`
//	    Port int `tlps:"port"`      // Exact integer decoding
//	}
//	err := tlps.Unmarshal([]byte(`const host = "localhost"; const port = 8080;`), &config)
func Unmarshal(data []byte, v any) error {
	d, err := Parse(data)
	if err != nil {
		return err
	}
	return d.Decode(v)
}

// UnmarshalNamed parses a document and decodes one named root value.
func UnmarshalNamed(data []byte, name string, v any) error {
	d, err := Parse(data)
	if err != nil {
		return err
	}
	return d.DecodeNamed(name, v)
}

// UnmarshalDefault parses a document and decodes its selected default value.
func UnmarshalDefault(data []byte, v any) error {
	d, err := Parse(data)
	if err != nil {
		return err
	}
	return d.DecodeDefault(v)
}

// Marshal returns the .tlps encoding of v.
//
// Struct fields are encoded as const declarations using the "tlps" struct tag
// or by converting the field name to lowerCamelCase.
// Anonymous fields are encoded as direct named nested fields and are not
// flattened.
func Marshal(v any) ([]byte, error) {
	rv := reflect.ValueOf(v)

	if rv.Kind() == reflect.Pointer {
		if rv.IsNil() {
			return nil, &InvalidMarshalError{Type: reflect.TypeOf(v)}
		}
		rv = rv.Elem()
	}

	if !rv.IsValid() {
		return nil, &InvalidMarshalError{Type: reflect.TypeOf(v)}
	}

	var buf bytes.Buffer
	if err := marshalTopLevel(rv, &buf, newMarshalState()); err != nil {
		return nil, err
	}

	return buf.Bytes(), nil
}

// MarshalIndent returns a deterministic TLPS encoding. The prefix and indent
// parameters are accepted for encoding/json-compatible call sites; TLPS
// always uses its canonical indentation.
func MarshalIndent(v any, prefix, indent string) ([]byte, error) {
	data, err := Marshal(v)
	if err != nil {
		return nil, err
	}
	return reindent(data, prefix, indent), nil
}

// Marshal returns the canonical encoding of the complete document root.
func (d *Document) Marshal() ([]byte, error) {
	return d.marshalDocument()
}

// MarshalIndent returns the canonical encoding of the complete document root.
func (d *Document) MarshalIndent(prefix, indent string) ([]byte, error) {
	data, err := d.Marshal()
	if err != nil {
		return nil, err
	}
	return reindent(data, prefix, indent), nil
}

// ---------------------------------------------------------------------------
// Parsed-document marshaling
// ---------------------------------------------------------------------------

// marshalDocument writes the complete parsed document in canonical TLPS
// syntax, preserving declaration order and retained schema information.
func (d *Document) marshalDocument() ([]byte, error) {
	if d == nil {
		return nil, &InvalidMarshalError{}
	}
	var buf bytes.Buffer
	budget := newTraversalBudget(d.limits)
	for _, declaration := range d.declarations {
		switch declaration.kind {
		case DeclarationConst:
			if err := checkCanonicalValue(declaration.value, budget); err != nil {
				return nil, fmt.Errorf("tlps: %w", err)
			}
			buf.WriteString("const ")
			buf.WriteString(declaration.name)
			if declaration.declaredType != nil {
				buf.WriteString(": ")
				buf.WriteString(declaration.declaredType.String())
			}
			buf.WriteString(" = ")
			if declaration.refPos != (token.Position{}) && len(declaration.dependencies) == 1 {
				buf.WriteString(declaration.dependencies[0])
			} else {
				if err := writePositionedValue(&buf, declaration.value); err != nil {
					return nil, err
				}
			}
			buf.WriteString(";\n")
		case DeclarationType:
			fmt.Fprintf(&buf, "type %s = %s;\n", declaration.name, declaration.declaredType)
		case DeclarationStruct:
			for _, name := range declaration.structDef.fields {
				if value := declaration.structDef.fieldDefs[name].defaultValue; value != nil {
					if err := checkCanonicalValue(value, budget); err != nil {
						return nil, fmt.Errorf("tlps: %w", err)
					}
				}
			}
			if err := writeStructDeclaration(&buf, declaration.structDef); err != nil {
				return nil, err
			}
		case DeclarationEnum:
			for _, member := range declaration.enum.members {
				if err := checkCanonicalValue(member.value, budget); err != nil {
					return nil, fmt.Errorf("tlps: %w", err)
				}
			}
			if err := writeEnumDeclaration(&buf, declaration.enum); err != nil {
				return nil, err
			}
		case DeclarationDefault:
			fmt.Fprintf(&buf, "default %s;\n", declaration.name)
		}
	}
	return buf.Bytes(), nil
}

func checkCanonicalValue(value *positionedValue, budget *traversalBudget) error {
	if value == nil {
		return nil
	}
	if err := budget.enter(value.pos, "canonical encoding"); err != nil {
		return err
	}
	defer budget.leave()
	if value.kind == valueArray {
		for _, child := range value.array {
			if err := checkCanonicalValue(child, budget); err != nil {
				return err
			}
		}
	}
	if value.kind == valueObject {
		for _, key := range value.objectKeys {
			if err := checkCanonicalValue(value.object[key], budget); err != nil {
				return err
			}
		}
	}
	return nil
}

func writeStructDeclaration(buf *bytes.Buffer, def *structDefinition) error {
	fmt.Fprintf(buf, "struct %s {\n", def.name)
	for _, name := range def.fields {
		field := def.fieldDefs[name]
		buf.WriteString("    ")
		buf.WriteString(name)
		if field.typ != nil {
			buf.WriteString(": ")
			buf.WriteString(field.typ.String())
		}
		if field.defaultValue != nil {
			buf.WriteString(" = ")
			if err := writePositionedValue(buf, field.defaultValue); err != nil {
				return err
			}
		}
		buf.WriteString(";\n")
	}
	buf.WriteString("};\n")
	return nil
}

func writeEnumDeclaration(buf *bytes.Buffer, def *enumDefinition) error {
	fmt.Fprintf(buf, "enum %s: %s {\n", def.name, def.backing)
	for _, member := range def.members {
		buf.WriteString("    ")
		buf.WriteString(member.name)
		buf.WriteString(" = ")
		if err := writePositionedValue(buf, member.value); err != nil {
			return err
		}
		buf.WriteString(";\n")
	}
	buf.WriteString("};\n")
	return nil
}

// writePositionedValue writes a parsed value using its canonical TLPS
// representation. Source-position metadata is used only for limit errors.
func writePositionedValue(buf *bytes.Buffer, value *positionedValue) error {
	if value == nil {
		buf.WriteString("null")
		return nil
	}
	switch value.kind {
	case valueNull:
		buf.WriteString("null")
	case valueBool:
		buf.WriteString(strconv.FormatBool(value.boolVal))
	case valueString:
		buf.WriteString(strconv.Quote(value.stringVal))
	case valueNumber:
		if (numericKind(value.typ) == TypeFloat32 || numericKind(value.typ) == TypeFloat64) && value.numberVal.Equal(Number("0")) {
			// Signed zero is normalized to positive zero for typed floats.
			buf.WriteString("0")
			break
		}
		buf.WriteString(value.numberVal.String())
	case valueArray:
		buf.WriteByte('[')
		for i, child := range value.array {
			if i > 0 {
				buf.WriteString(", ")
			}
			if err := writePositionedValue(buf, child); err != nil {
				return err
			}
		}
		buf.WriteByte(']')
	case valueObject:
		if value.structName != "" {
			if value.unionDiscriminator != "" {
				return fmt.Errorf("tlps: union discriminator cannot be encoded on struct instantiation %s", value.structName)
			}
			buf.WriteString(value.structName)
			if value.forced {
				buf.WriteByte('!')
			}
			buf.WriteByte('{')
			for i, key := range value.objectKeys {
				if i > 0 {
					buf.WriteString(", ")
				}
				buf.WriteString(formatObjectKey(key))
				buf.WriteString(" = ")
				if err := writePositionedValue(buf, value.object[key]); err != nil {
					return err
				}
			}
			buf.WriteByte('}')
			break
		}
		buf.WriteByte('{')
		first := true
		if value.unionDiscriminator != "" {
			buf.WriteString(strconv.Quote(unionDiscriminatorKey))
			buf.WriteString(": ")
			buf.WriteString(strconv.Quote(value.unionDiscriminator))
			first = false
		}
		for i, key := range value.objectKeys {
			if !first || i > 0 {
				buf.WriteString(", ")
			}
			buf.WriteString(formatObjectKey(key))
			buf.WriteString(": ")
			if err := writePositionedValue(buf, value.object[key]); err != nil {
				return err
			}
		}
		buf.WriteByte('}')
	default:
		return fmt.Errorf("tlps: unsupported internal value kind %d", value.kind)
	}
	return nil
}

// Builder constructs a TLPS document with multiple named root values.
type Builder struct {
	values      []builderValue
	defaultName string
}

type builderValue struct {
	name  string
	value any
}

// NewBuilder returns an empty document builder.
func NewBuilder() *Builder { return &Builder{} }

// Const adds a named top-level constant.
func (b *Builder) Const(name string, v any) error {
	if !validConstName(name) {
		return fmt.Errorf("tlps: invalid const name %q", name)
	}
	for _, existing := range b.values {
		if existing.name == name {
			return fmt.Errorf("tlps: duplicate const %q", name)
		}
	}
	b.values = append(b.values, builderValue{name: name, value: v})
	return nil
}

// Default selects an existing constant for DecodeDefault callers.
func (b *Builder) Default(name string) error {
	if b.defaultName != "" {
		return fmt.Errorf("tlps: duplicate default declaration")
	}
	for _, existing := range b.values {
		if existing.name == name {
			b.defaultName = name
			return nil
		}
	}
	return fmt.Errorf("tlps: default target %q not found", name)
}

// Build returns the parsed document represented by the builder.
func (b *Builder) Build() (*Document, error) {
	var buf bytes.Buffer
	state := newMarshalState()
	for _, value := range b.values {
		if err := writeConst(value.name, reflect.ValueOf(value.value), &buf, state); err != nil {
			return nil, err
		}
	}
	if b.defaultName != "" {
		fmt.Fprintf(&buf, "default %s;\n", b.defaultName)
	}
	return Parse(buf.Bytes())
}

// Decoder reads and decodes .tlps values from an input stream.
type Decoder struct {
	r      io.Reader
	limits Limits
}

// NewDecoder returns a new Decoder that reads from r.
func NewDecoder(r io.Reader) *Decoder {
	return &Decoder{r: r, limits: DefaultLimits()}
}

// SetLimits configures resource limits used by Parse and decode helpers.
func (d *Decoder) SetLimits(limits Limits) {
	d.limits = normalizeLimits(limits)
}

// Decode reads the next .tlps schema data from the input stream
// and stores it in the value pointed to by v.
func (d *Decoder) Decode(v any) error {
	doc, err := d.Parse()
	if err != nil {
		return err
	}
	return doc.Decode(v)
}

// Parse reads and parses the next .tlps document from the input stream.
func (d *Decoder) Parse() (*Document, error) {
	maxRead := d.limits.MaxInputBytes
	data, err := io.ReadAll(io.LimitReader(d.r, limitedReadSize(maxRead)))
	if err != nil {
		return nil, fmt.Errorf("tlps: %w", err)
	}
	if int64(len(data)) > d.limits.MaxInputBytes {
		return nil, fmt.Errorf("tlps: input exceeds configured limit")
	}
	return ParseWithLimits(data, d.limits)
}

// DecodeNamed parses the stream and decodes one named root value.
func (d *Decoder) DecodeNamed(name string, v any) error {
	doc, err := d.Parse()
	if err != nil {
		return err
	}
	return doc.DecodeNamed(name, v)
}

// DecodeDefault parses the stream and decodes its selected default value.
func (d *Decoder) DecodeDefault(v any) error {
	doc, err := d.Parse()
	if err != nil {
		return err
	}
	return doc.DecodeDefault(v)
}

// Encoder writes .tlps encoding of values to an output stream.
type Encoder struct {
	w      io.Writer
	prefix string
	indent string
}

// NewEncoder returns a new Encoder that writes to w.
func NewEncoder(w io.Writer) *Encoder {
	return &Encoder{w: w}
}

// SetIndent configures encoding/json-compatible formatting options. TLPS
// output remains canonical and deterministic.
func (e *Encoder) SetIndent(prefix, indent string) {
	e.prefix = prefix
	e.indent = indent
}

// Encode writes the .tlps encoding of v to the stream.
func (e *Encoder) Encode(v any) error {
	var data []byte
	var err error
	if e.indent != "" || e.prefix != "" {
		data, err = MarshalIndent(v, e.prefix, e.indent)
	} else {
		data, err = Marshal(v)
	}
	if err != nil {
		return err
	}
	return writeAll(e.w, data)
}

// EncodeDocument writes a complete parsed document.
func (e *Encoder) EncodeDocument(doc *Document) error {
	data, err := doc.MarshalIndent(e.prefix, e.indent)
	if err != nil {
		return err
	}
	return writeAll(e.w, data)
}

func validConstName(name string) bool {
	return validIdentifier(name) && !isReservedTypeName(name)
}

func validIdentifier(name string) bool {
	l := lexer.New("const " + name + " = null;")
	if tok := l.NextToken(); tok.Type != token.CONST {
		return false
	}
	if tok := l.NextToken(); tok.Type != token.IDENT || tok.Literal != name {
		return false
	}
	return l.NextToken().Type == token.ASSIGN
}

func reindent(data []byte, prefix, indent string) []byte {
	if prefix == "" && indent == "    " {
		return data
	}
	lines := strings.SplitAfter(string(data), "\n")
	var out bytes.Buffer
	for _, line := range lines {
		if line == "" {
			continue
		}
		content := strings.TrimSuffix(line, "\n")
		newline := ""
		if strings.HasSuffix(line, "\n") {
			newline = "\n"
		}
		spaces := 0
		for spaces < len(content) && content[spaces] == ' ' {
			spaces++
		}
		depth := spaces / 4
		out.WriteString(prefix)
		out.WriteString(strings.Repeat(indent, depth))
		out.WriteString(content[spaces:])
		out.WriteString(newline)
	}
	return out.Bytes()
}

func writeAll(w io.Writer, data []byte) error {
	for len(data) > 0 {
		n, err := w.Write(data)
		if n < 0 || n > len(data) {
			return io.ErrShortWrite
		}
		data = data[n:]
		if err != nil {
			return err
		}
		if n == 0 {
			return io.ErrShortWrite
		}
	}
	return nil
}

// ---------------------------------------------------------------------------
// Error types
// ---------------------------------------------------------------------------

// InvalidUnmarshalError describes an invalid argument passed to Unmarshal.
type InvalidUnmarshalError struct {
	Type reflect.Type
}

func (e *InvalidUnmarshalError) Error() string {
	if e.Type == nil {
		return "tlps: Unmarshal(nil)"
	}
	if e.Type.Kind() != reflect.Pointer {
		return fmt.Sprintf("tlps: Unmarshal(non-pointer %s)", e.Type)
	}
	return fmt.Sprintf("tlps: Unmarshal(nil %s)", e.Type)
}

// InvalidMarshalError describes an invalid argument passed to Marshal.
type InvalidMarshalError struct {
	Type reflect.Type
}

func (e *InvalidMarshalError) Error() string {
	if e.Type == nil {
		return "tlps: Marshal(nil)"
	}
	return fmt.Sprintf("tlps: Marshal(invalid type %s)", e.Type)
}

// ---------------------------------------------------------------------------
// Marshaler
// ---------------------------------------------------------------------------

const cyclicMarshalError = "tlps: cannot marshal cyclic value"

type marshalReference struct {
	kind reflect.Kind
	typ  reflect.Type
	ptr  uintptr
	len  int
	cap  int
}

type marshalState struct {
	active map[marshalReference]struct{}
}

func newMarshalState() *marshalState {
	return &marshalState{active: make(map[marshalReference]struct{})}
}

func (s *marshalState) enterReference(rv reflect.Value) (func(), bool) {
	ref, ok := marshalReferenceOf(rv)
	if !ok {
		return func() {}, true
	}
	if _, exists := s.active[ref]; exists {
		return nil, false
	}
	s.active[ref] = struct{}{}
	return func() { delete(s.active, ref) }, true
}

func marshalReferenceOf(rv reflect.Value) (marshalReference, bool) {
	switch rv.Kind() {
	case reflect.Pointer, reflect.Map:
		ptr := rv.Pointer()
		if ptr == 0 {
			return marshalReference{}, false
		}
		return marshalReference{kind: rv.Kind(), typ: rv.Type(), ptr: ptr}, true
	case reflect.Slice:
		ptr := rv.Pointer()
		if ptr == 0 {
			return marshalReference{}, false
		}
		return marshalReference{
			kind: reflect.Slice,
			typ:  rv.Type(),
			ptr:  ptr,
			len:  rv.Len(),
			cap:  rv.Cap(),
		}, true
	default:
		return marshalReference{}, false
	}
}

func marshalTopLevel(rv reflect.Value, buf *bytes.Buffer, state *marshalState) error {
	switch rv.Kind() {
	case reflect.Struct:
		rt := rv.Type()
		seen := make(map[string]struct{}, rv.NumField())
		for i := 0; i < rv.NumField(); i++ {
			field := rt.Field(i)
			if !field.IsExported() {
				continue
			}
			name := fieldTagName(field)
			if name == "" {
				name = lowerCamelCase(field.Name)
			}
			if _, exists := seen[name]; exists {
				return fmt.Errorf("tlps: duplicate top-level const name %q", name)
			}
			seen[name] = struct{}{}
			if err := writeConst(name, rv.Field(i), buf, state); err != nil {
				return err
			}
		}
	case reflect.Map:
		if rv.IsNil() {
			return fmt.Errorf("tlps: cannot marshal nil map")
		}
		leave, err := state.enterReference(rv)
		if !err {
			return fmt.Errorf("%s", cyclicMarshalError)
		}
		defer leave()
		keys := rv.MapKeys()
		for _, key := range keys {
			if key.Kind() != reflect.String {
				return fmt.Errorf("tlps: map keys must be strings")
			}
		}
		sort.Slice(keys, func(i, j int) bool { return keys[i].String() < keys[j].String() })
		for _, key := range keys {
			if err := writeConst(key.String(), rv.MapIndex(key), buf, state); err != nil {
				return err
			}
		}
	default:
		return fmt.Errorf("tlps: cannot marshal %s (must be struct or map with string keys)", rv.Kind())
	}
	return nil
}

func writeConst(name string, rv reflect.Value, buf *bytes.Buffer, state *marshalState) error {
	if !validConstName(name) {
		return fmt.Errorf("tlps: invalid const name %q", name)
	}
	if !rv.IsValid() {
		fmt.Fprintf(buf, "const %s = null;\n", name)
		return nil
	}
	// Handle null for pointer types
	if rv.Kind() == reflect.Pointer && rv.IsNil() {
		fmt.Fprintf(buf, "const %s = null;\n", name)
		return nil
	}

	// Handle null for interface types
	if rv.Kind() == reflect.Interface && rv.IsNil() {
		fmt.Fprintf(buf, "const %s = null;\n", name)
		return nil
	}

	// Unwrap pointers for non-null values
	for rv.Kind() == reflect.Pointer {
		if rv.IsNil() {
			fmt.Fprintf(buf, "const %s = null;\n", name)
			return nil
		}
		leave, ok := state.enterReference(rv)
		if !ok {
			return fmt.Errorf("%s", cyclicMarshalError)
		}
		defer leave()
		rv = rv.Elem()
	}
	if number, ok := rv.Interface().(Number); ok {
		if !validNumberLexeme(string(number)) {
			return fmt.Errorf("tlps: invalid Number %q", number)
		}
		fmt.Fprintf(buf, "const %s = %s;\n", name, number)
		return nil
	}

	switch rv.Kind() {
	case reflect.String:
		fmt.Fprintf(buf, "const %s = %s;\n", name, strconv.Quote(rv.String()))
	case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
		// Integers are marshaled as exact decimal number literals.
		fmt.Fprintf(buf, "const %s = %d;\n", name, rv.Int())
	case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
		fmt.Fprintf(buf, "const %s = %d;\n", name, rv.Uint())
	case reflect.Float32, reflect.Float64:
		if math.IsNaN(rv.Float()) || math.IsInf(rv.Float(), 0) {
			return fmt.Errorf("tlps: cannot marshal non-finite float")
		}
		bitSize := 64
		if rv.Kind() == reflect.Float32 {
			bitSize = 32
		}
		fmt.Fprintf(buf, "const %s = %s;\n", name, strconv.FormatFloat(rv.Float(), 'f', -1, bitSize))
	case reflect.Bool:
		fmt.Fprintf(buf, "const %s = %t;\n", name, rv.Bool())
	case reflect.Interface:
		// Extract concrete value and recurse
		concrete := rv.Interface()
		concreteRV := reflect.ValueOf(concrete)
		return writeConst(name, concreteRV, buf, state)
	case reflect.Slice, reflect.Array:
		return writeSliceConst(name, rv, buf, state)
	case reflect.Struct:
		return writeStructConst(name, rv, buf, "", state)
	case reflect.Map:
		return writeMapConst(name, rv, buf, "", state)
	default:
		return fmt.Errorf("tlps: unsupported type %s", rv.Kind())
	}
	return nil
}

func writeSliceConst(name string, rv reflect.Value, buf *bytes.Buffer, state *marshalState) error {
	leave, ok := state.enterReference(rv)
	if !ok {
		return fmt.Errorf("%s", cyclicMarshalError)
	}
	defer leave()
	fmt.Fprintf(buf, "const %s = [", name)
	for i := 0; i < rv.Len(); i++ {
		if i > 0 {
			buf.WriteString(", ")
		}
		if err := writeElement(rv.Index(i), buf, state); err != nil {
			return err
		}
	}
	buf.WriteString("];\n")
	return nil
}

func writeElement(rv reflect.Value, buf *bytes.Buffer, state *marshalState) error {
	if !rv.IsValid() {
		buf.WriteString("null")
		return nil
	}
	// Handle null for pointer types
	if rv.Kind() == reflect.Pointer && rv.IsNil() {
		buf.WriteString("null")
		return nil
	}

	// Handle null for interface types
	if rv.Kind() == reflect.Interface && rv.IsNil() {
		buf.WriteString("null")
		return nil
	}

	// Unwrap pointers for non-null values
	for rv.Kind() == reflect.Pointer {
		if rv.IsNil() {
			buf.WriteString("null")
			return nil
		}
		leave, ok := state.enterReference(rv)
		if !ok {
			return fmt.Errorf("%s", cyclicMarshalError)
		}
		defer leave()
		rv = rv.Elem()
	}
	if number, ok := rv.Interface().(Number); ok {
		if !validNumberLexeme(string(number)) {
			return fmt.Errorf("tlps: invalid Number %q", number)
		}
		buf.WriteString(string(number))
		return nil
	}

	// Handle interface{} values by extracting the concrete value BEFORE the switch
	if rv.Kind() == reflect.Interface {
		// Get the concrete value contained in the interface
		concrete := rv.Interface()
		// Create a new reflect.Value from the concrete value
		concreteRV := reflect.ValueOf(concrete)
		return writeElement(concreteRV, buf, state)
	}

	switch rv.Kind() {
	case reflect.String:
		buf.WriteString(strconv.Quote(rv.String()))
	case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
		buf.WriteString(strconv.FormatInt(rv.Int(), 10))
	case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
		buf.WriteString(strconv.FormatUint(rv.Uint(), 10))
	case reflect.Float32, reflect.Float64:
		if math.IsNaN(rv.Float()) || math.IsInf(rv.Float(), 0) {
			return fmt.Errorf("tlps: cannot marshal non-finite float")
		}
		bitSize := 64
		if rv.Kind() == reflect.Float32 {
			bitSize = 32
		}
		buf.WriteString(strconv.FormatFloat(rv.Float(), 'f', -1, bitSize))
	case reflect.Bool:
		buf.WriteString(strconv.FormatBool(rv.Bool()))
	case reflect.Slice:
		leave, ok := state.enterReference(rv)
		if !ok {
			return fmt.Errorf("%s", cyclicMarshalError)
		}
		defer leave()
		buf.WriteString("[")
		for i := 0; i < rv.Len(); i++ {
			if i > 0 {
				buf.WriteString(", ")
			}
			if err := writeElement(rv.Index(i), buf, state); err != nil {
				return err
			}
		}
		buf.WriteString("]")
	case reflect.Array:
		buf.WriteString("[")
		for i := 0; i < rv.Len(); i++ {
			if i > 0 {
				buf.WriteString(", ")
			}
			if err := writeElement(rv.Index(i), buf, state); err != nil {
				return err
			}
		}
		buf.WriteString("]")
	case reflect.Struct:
		return writeInlineStruct(rv, buf, "", state)
	case reflect.Map:
		return writeInlineMap(rv, buf, "", state)
	default:
		return fmt.Errorf("tlps: unsupported element type %s", rv.Kind())
	}
	return nil
}

func writeStructConst(name string, rv reflect.Value, buf *bytes.Buffer, indent string, state *marshalState) error {
	fmt.Fprintf(buf, "const %s = {\n", name)
	if err := writeStructFields(rv, buf, indent+"    ", state); err != nil {
		return err
	}
	buf.WriteString(indent + "};\n")
	return nil
}

func writeInlineStruct(rv reflect.Value, buf *bytes.Buffer, indent string, state *marshalState) error {
	buf.WriteString("{\n")
	if err := writeStructFields(rv, buf, indent+"    ", state); err != nil {
		return err
	}
	buf.WriteString(indent + "}")
	return nil
}

func writeStructFields(rv reflect.Value, buf *bytes.Buffer, indent string, state *marshalState) error {
	rt := rv.Type()
	first := true
	seen := make(map[string]struct{}, rv.NumField())
	for i := 0; i < rv.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() {
			continue
		}
		if !first {
			buf.WriteString(",\n")
		}
		first = false

		fName := fieldTagName(field)
		if fName == "" {
			fName = lowerCamelCase(field.Name)
		}
		if _, exists := seen[fName]; exists {
			return fmt.Errorf("tlps: duplicate object key %q", fName)
		}
		seen[fName] = struct{}{}
		buf.WriteString(indent + formatObjectKey(fName) + ": ")
		if err := writeElement(rv.Field(i), buf, state); err != nil {
			return err
		}
	}
	if !first {
		buf.WriteString("\n")
	}
	return nil
}

func writeMapConst(name string, rv reflect.Value, buf *bytes.Buffer, indent string, state *marshalState) error {
	if rv.Type().Key().Kind() != reflect.String {
		return fmt.Errorf("tlps: map keys must be strings")
	}
	if rv.IsNil() {
		fmt.Fprintf(buf, "const %s = null;\n", name)
		return nil
	}
	leave, ok := state.enterReference(rv)
	if !ok {
		return fmt.Errorf("%s", cyclicMarshalError)
	}
	defer leave()
	fmt.Fprintf(buf, "const %s = {\n", name)
	if err := writeMapFields(rv, buf, indent+"    ", state); err != nil {
		return err
	}
	buf.WriteString(indent + "};\n")
	return nil
}

func writeInlineMap(rv reflect.Value, buf *bytes.Buffer, indent string, state *marshalState) error {
	if rv.Type().Key().Kind() != reflect.String {
		return fmt.Errorf("tlps: map keys must be strings")
	}
	if rv.IsNil() {
		buf.WriteString("null")
		return nil
	}
	leave, ok := state.enterReference(rv)
	if !ok {
		return fmt.Errorf("%s", cyclicMarshalError)
	}
	defer leave()
	buf.WriteString("{\n")
	if err := writeMapFields(rv, buf, indent+"    ", state); err != nil {
		return err
	}
	buf.WriteString(indent + "}")
	return nil
}

func writeMapFields(rv reflect.Value, buf *bytes.Buffer, indent string, state *marshalState) error {
	keys := rv.MapKeys()
	for _, key := range keys {
		if key.Kind() != reflect.String {
			return fmt.Errorf("tlps: map keys must be strings")
		}
	}
	sort.Slice(keys, func(i, j int) bool { return keys[i].String() < keys[j].String() })
	first := true
	for _, key := range keys {
		if !first {
			buf.WriteString(",\n")
		}
		first = false
		buf.WriteString(indent + formatObjectKey(key.String()) + ": ")
		if err := writeElement(rv.MapIndex(key), buf, state); err != nil {
			return err
		}
	}
	if !first {
		buf.WriteString("\n")
	}
	return nil
}

func formatObjectKey(key string) string {
	if validIdentifier(key) {
		return key
	}
	return strconv.Quote(key)
}

// lowerCamelCase converts a Go-style exported identifier to the key generated
// by TLPS. Acronym runs are kept together, so HTTPServer becomes httpServer
// and URL becomes url. Separators are treated as word boundaries.
func lowerCamelCase(s string) string {
	runes := []rune(s)
	words := make([][]rune, 0, 4)
	word := make([]rune, 0, len(runes))
	flush := func() {
		if len(word) != 0 {
			words = append(words, word)
			word = nil
		}
	}

	for i, r := range runes {
		if r == '_' {
			flush()
			continue
		}
		if len(word) != 0 {
			prev := word[len(word)-1]
			var next rune
			if i+1 < len(runes) {
				next = runes[i+1]
			}
			boundary := isUppercase(r) &&
				(unicode.IsLower(prev) || unicode.IsDigit(prev) ||
					(isUppercase(prev) && unicode.IsLower(next)))
			if boundary {
				flush()
			}
		}
		word = append(word, r)
	}
	flush()

	if len(words) == 0 {
		return ""
	}
	var result []rune
	for i, current := range words {
		for j, r := range current {
			r = unicode.ToLower(r)
			if i > 0 && j == 0 {
				r = unicode.ToUpper(r)
			}
			result = append(result, r)
		}
	}
	return string(result)
}

func isUppercase(r rune) bool {
	return unicode.IsUpper(r) || unicode.IsTitle(r)
}
