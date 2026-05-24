// Package tlpconfig provides a lightweight, single-pass parser for .tlpconfig configuration files.
//
// It implements a data-only subset of TulipScript syntax, enabling developers
// to use TulipScript's configuration syntax without the full language runtime.
//
// The parser performs zero intermediate allocations: tokens are consumed from
// the lexer and directly converted into Go values via reflection in a single pass.
//
// The API is designed to match encoding/json for familiarity:
//
//	Unmarshal(data []byte, v any) error
//	Marshal(v any) ([]byte, error)
//	UnmarshalFile(path string, v any) error
//
// # Type System
//
// TulipScript config has strict type rules:
//
//  - number: Always float64 (use float64 or float32 fields in Go structs)
//  - string: Go string or *string (for nullable)
//  - bool:   Go bool or *bool (for nullable)
//  - null:   Assigned to pointer fields (*string, *float64, *bool, etc.)
//
// Type Mappings:
//  TulipScript      Go Struct Field
//  -------------     ----------------
//  number        →   float64 or float32
//  string        →   string or *string (nullable)
//  bool          →   bool or *bool (nullable)
//  null          →   *T (pointer) or interface{}
//  []            →   []T or []*T
//  {}            →   struct or map[string]any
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
// # Return Statement
//
// A return statement selects a single const as the output value, populating
// only that const's fields into the target struct. This is useful when a config
// file declares multiple objects but only one should be decoded:
//
//	const defaults = { host: "0.0.0.0", port: 80 };
//	const production = { host: "example.com", port: 443, tls: true };
//	return production;
//
// When decoded into a struct, only the "production" object's keys are used.
// Without a return statement, all const declarations populate the target.
//
// # Optional/Nullable Types
//
// Use pointer types to represent nullable fields (TulipScript's Type? convention):
//
//	type Config struct {
//	    Name     *string  `tlpc:"name"`      // null → nil
//	    Port     *float64 `tlpc:"port"`      // null → nil
//	    Enabled  *bool    `tlpc:"enabled"`   // null → nil
//	    Required  string  `tlpc:"required"`  // null → error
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
//	tlpc: 1:12: cannot set string into float64
//
//	   1 | const port = "not a number";
//	                 ^
package tlpconfig

import (
	"bytes"
	"fmt"
	"io"
	"os"
	"reflect"
	"sort"
	"strconv"
)

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

// Unmarshal parses .tlpconfig configuration data and stores the result in the value
// pointed to by v. The value must be a non-nil pointer to a struct or map.
//
// Struct fields are matched by const declaration name using the "tlpc" struct tag
// or by converting the name to PascalCase.
//
//	var config struct {
//	    Host string `tlpc:"host"`
//	    Port float64 `tlpc:"port"`  // Use float64 for number type
//	}
//	err := tlpconfig.Unmarshal([]byte(`const host = "localhost"; const port = 8080;`), &config)
func Unmarshal(data []byte, v any) error {
	rv := reflect.ValueOf(v)
	if rv.Kind() != reflect.Pointer || rv.IsNil() {
		return &InvalidUnmarshalError{Type: reflect.TypeOf(v)}
	}

	d := newDecoder(string(data))
	return d.decode(rv)
}

// UnmarshalFile reads and parses a .tlpconfig configuration file.
func UnmarshalFile(path string, v any) error {
	data, err := os.ReadFile(path)
	if err != nil {
		return fmt.Errorf("tlpc: %w", err)
	}
	return Unmarshal(data, v)
}

// Marshal returns the .tlpconfig encoding of v.
//
// Struct fields are encoded as const declarations using the "tlpc" struct tag
// or by converting the field name to kebab-case.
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
	if err := marshalTopLevel(rv, &buf); err != nil {
		return nil, err
	}

	return buf.Bytes(), nil
}

// Decoder reads and decodes .tlpconfig values from an input stream.
type Decoder struct {
	r io.Reader
}

// NewDecoder returns a new Decoder that reads from r.
func NewDecoder(r io.Reader) *Decoder {
	return &Decoder{r: r}
}

// Decode reads the next .tlpconfig configuration from the input stream
// and stores it in the value pointed to by v.
func (d *Decoder) Decode(v any) error {
	data, err := io.ReadAll(d.r)
	if err != nil {
		return fmt.Errorf("tlpc: %w", err)
	}
	return Unmarshal(data, v)
}

// Encoder writes .tlpconfig encoding of values to an output stream.
type Encoder struct {
	w io.Writer
}

// NewEncoder returns a new Encoder that writes to w.
func NewEncoder(w io.Writer) *Encoder {
	return &Encoder{w: w}
}

// Encode writes the .tlpconfig encoding of v to the stream.
func (e *Encoder) Encode(v any) error {
	data, err := Marshal(v)
	if err != nil {
		return err
	}
	_, err = e.w.Write(data)
	return err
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
		return "tlpc: Unmarshal(nil)"
	}
	if e.Type.Kind() != reflect.Pointer {
		return fmt.Sprintf("tlpc: Unmarshal(non-pointer %s)", e.Type)
	}
	return fmt.Sprintf("tlpc: Unmarshal(nil %s)", e.Type)
}

// InvalidMarshalError describes an invalid argument passed to Marshal.
type InvalidMarshalError struct {
	Type reflect.Type
}

func (e *InvalidMarshalError) Error() string {
	if e.Type == nil {
		return "tlpc: Marshal(nil)"
	}
	return fmt.Sprintf("tlpc: Marshal(invalid type %s)", e.Type)
}

// ---------------------------------------------------------------------------
// Marshaler
// ---------------------------------------------------------------------------

func marshalTopLevel(rv reflect.Value, buf *bytes.Buffer) error {
	switch rv.Kind() {
	case reflect.Struct:
		rt := rv.Type()
		for i := 0; i < rv.NumField(); i++ {
			field := rt.Field(i)
			if !field.IsExported() {
				continue
			}
			name := fieldTagName(field)
			if name == "" {
				name = toKebabCase(field.Name)
			}
			if err := writeConst(name, rv.Field(i), buf); err != nil {
				return err
			}
		}
	case reflect.Map:
		if rv.IsNil() {
			return fmt.Errorf("tlpc: cannot marshal nil map")
		}
		iter := rv.MapRange()
		for iter.Next() {
			key := iter.Key()
			if key.Kind() != reflect.String {
				return fmt.Errorf("tlpc: map keys must be strings")
			}
			if err := writeConst(key.String(), iter.Value(), buf); err != nil {
				return err
			}
		}
	default:
		return fmt.Errorf("tlpc: cannot marshal %s (must be struct or map with string keys)", rv.Kind())
	}
	return nil
}

func writeConst(name string, rv reflect.Value, buf *bytes.Buffer) error {
	// Handle null for pointer types
	if rv.Kind() == reflect.Pointer && rv.IsNil() {
		buf.WriteString(fmt.Sprintf("const %s = null;\n", name))
		return nil
	}

	// Handle null for interface types
	if rv.Kind() == reflect.Interface && rv.IsNil() {
		buf.WriteString(fmt.Sprintf("const %s = null;\n", name))
		return nil
	}

	// Unwrap pointers for non-null values
	for rv.Kind() == reflect.Pointer {
		if rv.IsNil() {
			buf.WriteString(fmt.Sprintf("const %s = null;\n", name))
			return nil
		}
		rv = rv.Elem()
	}

	switch rv.Kind() {
	case reflect.String:
		buf.WriteString(fmt.Sprintf("const %s = %s;\n", name, strconv.Quote(rv.String())))
	case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
		// Integers are marshaled as numbers (become float64 in TulipScript)
		buf.WriteString(fmt.Sprintf("const %s = %d;\n", name, rv.Int()))
	case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
		buf.WriteString(fmt.Sprintf("const %s = %d;\n", name, rv.Uint()))
	case reflect.Float32, reflect.Float64:
		buf.WriteString(fmt.Sprintf("const %s = %s;\n", name, strconv.FormatFloat(rv.Float(), 'f', -1, 64)))
	case reflect.Bool:
		buf.WriteString(fmt.Sprintf("const %s = %t;\n", name, rv.Bool()))
	case reflect.Interface:
		// Extract concrete value and recurse
		concrete := rv.Interface()
		concreteRV := reflect.ValueOf(concrete)
		return writeConst(name, concreteRV, buf)
	case reflect.Slice, reflect.Array:
		return writeSliceConst(name, rv, buf)
	case reflect.Struct:
		return writeStructConst(name, rv, buf, "")
	case reflect.Map:
		return writeMapConst(name, rv, buf, "")
	default:
		return fmt.Errorf("tlpc: unsupported type %s", rv.Kind())
	}
	return nil
}

func writeSliceConst(name string, rv reflect.Value, buf *bytes.Buffer) error {
	buf.WriteString(fmt.Sprintf("const %s = [", name))
	for i := 0; i < rv.Len(); i++ {
		if i > 0 {
			buf.WriteString(", ")
		}
		if err := writeElement(rv.Index(i), buf); err != nil {
			return err
		}
	}
	buf.WriteString("];\n")
	return nil
}

func writeElement(rv reflect.Value, buf *bytes.Buffer) error {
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
		rv = rv.Elem()
	}

	// Handle interface{} values by extracting the concrete value BEFORE the switch
	if rv.Kind() == reflect.Interface {
		// Get the concrete value contained in the interface
		concrete := rv.Interface()
		// Create a new reflect.Value from the concrete value
		concreteRV := reflect.ValueOf(concrete)
		return writeElement(concreteRV, buf)
	}

	switch rv.Kind() {
	case reflect.String:
		buf.WriteString(strconv.Quote(rv.String()))
	case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
		buf.WriteString(strconv.FormatInt(rv.Int(), 10))
	case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
		buf.WriteString(strconv.FormatUint(rv.Uint(), 10))
	case reflect.Float32, reflect.Float64:
		buf.WriteString(strconv.FormatFloat(rv.Float(), 'f', -1, 64))
	case reflect.Bool:
		buf.WriteString(strconv.FormatBool(rv.Bool()))
	case reflect.Slice, reflect.Array:
		buf.WriteString("[")
		for i := 0; i < rv.Len(); i++ {
			if i > 0 {
				buf.WriteString(", ")
			}
			if err := writeElement(rv.Index(i), buf); err != nil {
				return err
			}
		}
		buf.WriteString("]")
	case reflect.Struct:
		return writeInlineStruct(rv, buf, "")
	case reflect.Map:
		return writeInlineMap(rv, buf, "")
	default:
		return fmt.Errorf("tlpc: unsupported element type %s", rv.Kind())
	}
	return nil
}

func writeStructConst(name string, rv reflect.Value, buf *bytes.Buffer, indent string) error {
	buf.WriteString(fmt.Sprintf("const %s = {\n", name))
	if err := writeStructFields(rv, buf, indent+"    "); err != nil {
		return err
	}
	buf.WriteString(indent + "};\n")
	return nil
}

func writeInlineStruct(rv reflect.Value, buf *bytes.Buffer, indent string) error {
	buf.WriteString("{\n")
	if err := writeStructFields(rv, buf, indent+"    "); err != nil {
		return err
	}
	buf.WriteString(indent + "}")
	return nil
}

func writeStructFields(rv reflect.Value, buf *bytes.Buffer, indent string) error {
	rt := rv.Type()
	first := true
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
			fName = toKebabCase(field.Name)
		}
		buf.WriteString(indent + fName + ": ")
		if err := writeElement(rv.Field(i), buf); err != nil {
			return err
		}
	}
	if !first {
		buf.WriteString("\n")
	}
	return nil
}

func writeMapConst(name string, rv reflect.Value, buf *bytes.Buffer, indent string) error {
	if rv.IsNil() {
		buf.WriteString(fmt.Sprintf("const %s = null;\n", name))
		return nil
	}
	buf.WriteString(fmt.Sprintf("const %s = {\n", name))
	if err := writeMapFields(rv, buf, indent+"    "); err != nil {
		return err
	}
	buf.WriteString(indent + "};\n")
	return nil
}

func writeInlineMap(rv reflect.Value, buf *bytes.Buffer, indent string) error {
	if rv.IsNil() {
		buf.WriteString("null")
		return nil
	}
	buf.WriteString("{\n")
	if err := writeMapFields(rv, buf, indent+"    "); err != nil {
		return err
	}
	buf.WriteString(indent + "}")
	return nil
}

func writeMapFields(rv reflect.Value, buf *bytes.Buffer, indent string) error {
	keys := rv.MapKeys()
	sort.Slice(keys, func(i, j int) bool { return keys[i].String() < keys[j].String() })
	first := true
	for _, key := range keys {
		if !first {
			buf.WriteString(",\n")
		}
		first = false
		buf.WriteString(indent + key.String() + ": ")
		if err := writeElement(rv.MapIndex(key), buf); err != nil {
			return err
		}
	}
	if !first {
		buf.WriteString("\n")
	}
	return nil
}

func toKebabCase(s string) string {
	var result []rune
	for i, r := range s {
		if i > 0 && r >= 'A' && r <= 'Z' {
			result = append(result, '-')
		}
		if r >= 'A' && r <= 'Z' {
			result = append(result, r+32)
		} else {
			result = append(result, r)
		}
	}
	return string(result)
}
