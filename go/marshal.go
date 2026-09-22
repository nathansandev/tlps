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
	"unicode/utf8"

	"github.com/nathansandev/tlps/go/lexer"
)

type outputBuffer struct {
	buf bytes.Buffer
	max int64
	err error
}

func newOutputBuffer(max int64) *outputBuffer { return &outputBuffer{max: max} }

func (b *outputBuffer) Write(p []byte) (int, error) {
	if b.err != nil {
		return 0, b.err
	}
	if b.max >= 0 && int64(b.buf.Len()) > b.max-int64(len(p)) {
		b.err = outputLimitDiagnostic()
		return 0, b.err
	}
	return b.buf.Write(p)
}

func (b *outputBuffer) WriteString(s string) (int, error) {
	if b.err != nil {
		return 0, b.err
	}
	if b.max >= 0 && int64(b.buf.Len()) > b.max-int64(len(s)) {
		b.err = outputLimitDiagnostic()
		return 0, b.err
	}
	return b.buf.WriteString(s)
}

func (b *outputBuffer) WriteByte(value byte) error {
	if b.err != nil {
		return b.err
	}
	if b.max >= 0 && int64(b.buf.Len()) >= b.max {
		b.err = outputLimitDiagnostic()
		return b.err
	}
	return b.buf.WriteByte(value)
}

func (b *outputBuffer) Bytes() []byte { return b.buf.Bytes() }
func (b *outputBuffer) Len() int      { return b.buf.Len() }
func (b *outputBuffer) Err() error    { return b.err }

func quoteCanonicalString(value string) (string, error) {
	if !utf8.ValidString(value) {
		return "", &DiagnosticError{msg: "cannot encode invalid UTF-8 string", code: CodeEncoding, phase: PhaseEncoding, severity: SeverityError}
	}
	const hex = "0123456789ABCDEF"
	var out strings.Builder
	out.Grow(len(value) + 2)
	out.WriteByte('"')
	for _, r := range value {
		switch r {
		case '"':
			out.WriteString(`\"`)
		case '\\':
			out.WriteString(`\\`)
		case '\b':
			out.WriteString(`\b`)
		case '\f':
			out.WriteString(`\f`)
		case '\n':
			out.WriteString(`\n`)
		case '\r':
			out.WriteString(`\r`)
		case '\t':
			out.WriteString(`\t`)
		default:
			if r < 0x20 {
				out.WriteString(`\u00`)
				out.WriteByte(hex[byte(r)>>4])
				out.WriteByte(hex[byte(r)&0x0f])
			} else {
				out.WriteRune(r)
			}
		}
	}
	out.WriteByte('"')
	return out.String(), nil
}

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
	return MarshalWithLimits(v, DefaultLimits())
}

// MarshalWithLimits returns the canonical TLPS encoding of v while enforcing
// the supplied output, traversal, collection, and string limits.
func MarshalWithLimits(v any, limits Limits) ([]byte, error) {
	limits = normalizeLimits(limits)
	rv := reflect.ValueOf(v)

	if rv.Kind() == reflect.Pointer {
		if rv.IsNil() {
			return nil, encodingDiagnostic(&InvalidMarshalError{Type: reflect.TypeOf(v)})
		}
		rv = rv.Elem()
	}

	if !rv.IsValid() {
		return nil, encodingDiagnostic(&InvalidMarshalError{Type: reflect.TypeOf(v)})
	}

	buf := newOutputBuffer(limits.MaxOutputBytes)
	if err := marshalTopLevel(rv, buf, newMarshalStateWithLimits(limits)); err != nil {
		return nil, encodingDiagnostic(err)
	}
	if err := buf.Err(); err != nil {
		return nil, encodingDiagnostic(err)
	}

	return append([]byte(nil), buf.Bytes()...), nil
}

// MarshalIndent returns a deterministic TLPS encoding. The prefix and indent
// parameters are accepted for encoding/json-compatible call sites; TLPS
// always uses its canonical indentation.
func MarshalIndent(v any, prefix, indent string) ([]byte, error) {
	return MarshalIndentWithLimits(v, prefix, indent, DefaultLimits())
}

// MarshalIndentWithLimits is MarshalIndent with explicit resource limits.
func MarshalIndentWithLimits(v any, prefix, indent string, limits Limits) ([]byte, error) {
	data, err := MarshalWithLimits(v, limits)
	if err != nil {
		return nil, err
	}
	limits = normalizeLimits(limits)
	result, err := reindentWithLimit(data, prefix, indent, limits.MaxOutputBytes)
	if err != nil {
		return nil, err
	}
	return result, nil
}

// Marshal returns the canonical encoding of the complete document root.
func (d *Document) Marshal() ([]byte, error) {
	data, err := d.marshalDocument()
	return data, encodingDiagnostic(err)
}

// MarshalIndent returns the canonical encoding of the complete document root.
func (d *Document) MarshalIndent(prefix, indent string) ([]byte, error) {
	if d == nil {
		return nil, &InvalidMarshalError{}
	}
	data, err := d.marshalDocumentWithLimits(d.limits)
	if err != nil {
		return nil, encodingDiagnostic(err)
	}
	result, err := reindentWithLimit(data, prefix, indent, normalizeLimits(d.limits).MaxOutputBytes)
	if err != nil {
		return nil, encodingDiagnostic(err)
	}
	return result, nil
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
	return d.marshalDocumentWithLimits(d.limits)
}

// MarshalWithLimits returns the canonical document encoding with explicit
// output and traversal limits.
func (d *Document) MarshalWithLimits(limits Limits) ([]byte, error) {
	data, err := d.marshalDocumentWithLimits(limits)
	return data, encodingDiagnostic(err)
}

func (d *Document) marshalDocumentWithLimits(limits Limits) ([]byte, error) {
	if d == nil {
		return nil, &InvalidMarshalError{}
	}
	effectiveLimits := normalizeLimits(limits)
	if err := preflightDocument(d.declarations, effectiveLimits); err != nil {
		return nil, err
	}
	buf := newOutputBuffer(effectiveLimits.MaxOutputBytes)
	budget := newTraversalBudget(effectiveLimits)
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
			if declaration.refPos != (lexer.Position{}) && len(declaration.dependencies) == 1 {
				buf.WriteString(declaration.dependencies[0])
			} else {
				if err := writeValueRecordAt(buf, declaration.value, 0, effectiveLimits); err != nil {
					return nil, err
				}
			}
			buf.WriteString(";\n")
		case DeclarationType:
			fmt.Fprintf(buf, "type %s = %s;\n", declaration.name, declaration.declaredType)
		case DeclarationStruct:
			for _, name := range declaration.structDef.fields {
				if value := declaration.structDef.fieldDefs[name].defaultValue; value != nil {
					if err := checkCanonicalValue(value, budget); err != nil {
						return nil, fmt.Errorf("tlps: %w", err)
					}
				}
			}
			if err := writeStructDeclaration(buf, declaration.structDef, effectiveLimits); err != nil {
				return nil, err
			}
		case DeclarationEnum:
			for _, member := range declaration.enum.members {
				if err := checkCanonicalValue(member.value, budget); err != nil {
					return nil, fmt.Errorf("tlps: %w", err)
				}
			}
			if err := writeEnumDeclaration(buf, declaration.enum, effectiveLimits); err != nil {
				return nil, err
			}
		case DeclarationDefault:
			fmt.Fprintf(buf, "default %s;\n", declaration.name)
		}
		if err := buf.Err(); err != nil {
			return nil, err
		}
	}
	if err := buf.Err(); err != nil {
		return nil, err
	}
	return append([]byte(nil), buf.Bytes()...), nil
}

func preflightDocument(declarations []*Declaration, limits Limits) error {
	if len(declarations) > limits.MaxDeclarations {
		return encodingLimit("declaration limit exceeded")
	}
	typeNodes := 0
	typeDepth := 0
	totalStructFields := 0
	totalEnumMembers := 0
	totalUnionBranches := 0
	for _, declaration := range declarations {
		if declaration == nil {
			continue
		}
		if len([]byte(declaration.name)) > limits.MaxIdentifierBytes {
			return encodingLimit("identifier length exceeds configured limit")
		}
		switch declaration.kind {
		case DeclarationConst:
			if err := preflightTypeDescription(declaration.declaredType, limits, &typeNodes, &typeDepth, &totalUnionBranches, 1); err != nil {
				return err
			}
		case DeclarationType:
			if err := preflightTypeDescription(declaration.declaredType, limits, &typeNodes, &typeDepth, &totalUnionBranches, 1); err != nil {
				return err
			}
		case DeclarationStruct:
			if declaration.structDef == nil {
				continue
			}
			fieldCount := len(declaration.structDef.fields)
			if fieldCount > limits.MaxStructFields {
				return encodingLimit("struct field limit exceeded")
			}
			if fieldCount > limits.MaxTotalStructFields-totalStructFields {
				return encodingLimit("total struct field limit exceeded")
			}
			totalStructFields += fieldCount
			var fieldKeyBytes int64
			for _, name := range declaration.structDef.fields {
				length := int64(len([]byte(name)))
				if len([]byte(name)) > limits.MaxIdentifierBytes || len([]byte(name)) > limits.MaxStringBytes || fieldKeyBytes > limits.MaxKeyBytes-length {
					return encodingLimit("object key length exceeds configured limit")
				}
				fieldKeyBytes += length
				field := declaration.structDef.fieldDefs[name]
				if field != nil {
					if err := preflightTypeDescription(field.typ, limits, &typeNodes, &typeDepth, &totalUnionBranches, 1); err != nil {
						return err
					}
				}
			}
		case DeclarationEnum:
			if declaration.enum == nil {
				continue
			}
			memberCount := len(declaration.enum.members)
			if memberCount > limits.MaxEnumMembers {
				return encodingLimit("enum member limit exceeded")
			}
			if memberCount > limits.MaxTotalEnumMembers-totalEnumMembers {
				return encodingLimit("total enum member limit exceeded")
			}
			totalEnumMembers += memberCount
			if err := preflightTypeDescription(declaration.enum.underlying, limits, &typeNodes, &typeDepth, &totalUnionBranches, 1); err != nil {
				return err
			}
			for _, member := range declaration.enum.members {
				if len([]byte(member.name)) > limits.MaxIdentifierBytes {
					return encodingLimit("identifier length exceeds configured limit")
				}
			}
		}
	}
	return nil
}

func preflightTypeDescription(typ *Type, limits Limits, nodes, maxDepth, totalUnionBranches *int, depth int) error {
	if typ == nil {
		return nil
	}
	if depth > limits.MaxTypeDepth {
		return encodingLimit("maximum type expression depth exceeded")
	}
	(*nodes)++
	if *nodes > limits.MaxTypeNodes {
		return encodingLimit("type node limit exceeded")
	}
	if typ.kind == TypeUnion && typ.name == "" {
		if len(typ.branches) > limits.MaxUnionBranches {
			return encodingLimit("union branch limit exceeded")
		}
		if len(typ.branches) > limits.MaxTotalUnionBranches-(*totalUnionBranches) {
			return encodingLimit("total union branch limit exceeded")
		}
		*totalUnionBranches += len(typ.branches)
		for _, branch := range typ.branches {
			if err := preflightTypeDescription(branch, limits, nodes, maxDepth, totalUnionBranches, depth+1); err != nil {
				return err
			}
		}
	}
	for _, arg := range typ.args {
		if err := preflightTypeDescription(arg, limits, nodes, maxDepth, totalUnionBranches, depth+1); err != nil {
			return err
		}
	}
	return nil
}

func checkCanonicalValue(value *valueRecord, budget *traversalBudget) error {
	if value == nil {
		return nil
	}
	if err := budget.enter(value.pos, "canonical encoding"); err != nil {
		return err
	}
	defer budget.leave()
	if value.kind == valueString && len([]byte(value.stringVal)) > budget.limits.MaxStringBytes {
		return encodingLimit("string length exceeds configured limit")
	}
	if value.kind == valueNumber {
		if err := numberLimitError(string(value.numberVal), budget.limits); err != nil {
			return encodingLimit("number digit or exponent limit exceeded")
		}
	}
	if value.kind == valueArray {
		if err := budget.chargeArray(value.pos, len(value.array), PhaseEncoding); err != nil {
			return err
		}
		for _, child := range value.array {
			if err := checkCanonicalValue(child, budget); err != nil {
				return err
			}
		}
	}
	if value.kind == valueObject {
		if err := budget.chargeKeys(value.pos, value.objectKeys, PhaseEncoding); err != nil {
			return err
		}
		if err := budget.chargeMap(value.pos, len(value.objectKeys), PhaseEncoding); err != nil {
			return err
		}
		for _, key := range value.objectKeys {
			if err := checkCanonicalValue(value.object[key], budget); err != nil {
				return err
			}
		}
	}
	return nil
}

func encodingLimit(message string) error {
	return &DiagnosticError{msg: message, code: CodeLimit, phase: PhaseEncoding, origin: "encoder", severity: SeverityError}
}

func checkStringLimit(value string, limits Limits) error {
	if len([]byte(value)) > limits.MaxStringBytes {
		return encodingLimit("string length exceeds configured limit")
	}
	return nil
}

func checkNumberLimit(value string, limits Limits) error {
	if err := numberLimitError(value, limits); err != nil {
		return encodingLimit("number digit or exponent limit exceeded")
	}
	return nil
}

func writeStructDeclaration(buf *outputBuffer, def *structDefinition, limits Limits) error {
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
			if err := writeValueRecordAt(buf, field.defaultValue, 1, limits); err != nil {
				return err
			}
		}
		buf.WriteString(";\n")
	}
	buf.WriteString("};\n")
	return nil
}

func writeEnumDeclaration(buf *outputBuffer, def *enumDefinition, limits Limits) error {
	fmt.Fprintf(buf, "enum %s: %s {\n", def.name, def.underlying)
	for _, member := range def.members {
		buf.WriteString("    ")
		buf.WriteString(member.name)
		buf.WriteString(" = ")
		if err := writeValueRecordAt(buf, member.value, 1, limits); err != nil {
			return err
		}
		buf.WriteString(";\n")
	}
	buf.WriteString("};\n")
	return nil
}

// writeValueRecordAt writes a parsed value using its canonical TLPS
// representation. Source-position metadata is used only for limit errors.
func writeValueRecordAt(buf *outputBuffer, value *valueRecord, level int, limits Limits) error {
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
		quoted, err := quoteCanonicalString(value.stringVal)
		if err != nil {
			return err
		}
		buf.WriteString(quoted)
	case valueNumber:
		if kind := numericKind(value.typ); kind == TypeFloat32 || kind == TypeFloat64 {
			equal, err := value.numberVal.EqualWithLimits(Number("0"), limits)
			if err != nil {
				return encodingLimit("number comparison limit exceeded")
			}
			if equal {
				buf.WriteString("0")
				break
			}
		}
		buf.WriteString(value.numberVal.String())
	case valueArray:
		buf.WriteByte('[')
		for i, child := range value.array {
			if i > 0 {
				buf.WriteString(", ")
			}
			if err := writeValueRecordAt(buf, child, level, limits); err != nil {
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
			keys := value.objectKeys
			first := true
			for _, key := range keys {
				if !first {
					buf.WriteString(", ")
				}
				first = false
				buf.WriteString(formatObjectKey(key))
				buf.WriteString(" = ")
				if err := writeValueRecordAt(buf, value.object[key], level, limits); err != nil {
					return err
				}
			}
			buf.WriteByte('}')
			break
		}
		buf.WriteByte('{')
		if value.unionDiscriminator != "" {
			quoted, err := quoteCanonicalString(unionDiscriminatorKey)
			if err != nil {
				return err
			}
			buf.WriteString(quoted)
			buf.WriteString(": ")
			quoted, err = quoteCanonicalString(value.unionDiscriminator)
			if err != nil {
				return err
			}
			buf.WriteString(quoted)
		}
		keys := value.objectKeys
		for i, key := range keys {
			if i > 0 || value.unionDiscriminator != "" {
				buf.WriteString(", ")
			}
			buf.WriteString(formatObjectKey(key))
			buf.WriteString(": ")
			if err := writeValueRecordAt(buf, value.object[key], level, limits); err != nil {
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
	limits      Limits
}

type builderValue struct {
	name  string
	value any
}

// NewBuilder returns an empty document builder.
func NewBuilder() *Builder { return NewBuilderWithLimits(DefaultLimits()) }

// NewBuilderWithLimits returns an empty builder with explicit resource limits.
func NewBuilderWithLimits(limits Limits) *Builder {
	return &Builder{limits: normalizeLimits(limits)}
}

// SetLimits changes the limits used when the builder is converted to a document.
func (b *Builder) SetLimits(limits Limits) {
	if b != nil {
		b.limits = normalizeLimits(limits)
	}
}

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
	limits := b.limits
	if limits.MaxOutputBytes == 0 {
		limits = DefaultLimits()
	}
	buf := newOutputBuffer(normalizeLimits(limits).MaxOutputBytes)
	state := newMarshalStateWithLimits(normalizeLimits(limits))
	for _, value := range b.values {
		if err := writeConst(value.name, reflect.ValueOf(value.value), buf, state); err != nil {
			return nil, err
		}
	}
	if b.defaultName != "" {
		fmt.Fprintf(buf, "default %s;\n", b.defaultName)
	}
	if err := buf.Err(); err != nil {
		return nil, err
	}
	return ParseWithLimits(buf.Bytes(), normalizeLimits(limits))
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
		return nil, inputLimitDiagnostic()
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
	limits Limits
}

// NewEncoder returns a new Encoder that writes to w.
func NewEncoder(w io.Writer) *Encoder {
	return &Encoder{w: w, limits: DefaultLimits()}
}

// SetLimits configures output and traversal limits for subsequent encodes.
func (e *Encoder) SetLimits(limits Limits) {
	if e != nil {
		e.limits = normalizeLimits(limits)
	}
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
		data, err = MarshalIndentWithLimits(v, e.prefix, e.indent, e.limits)
	} else {
		data, err = MarshalWithLimits(v, e.limits)
	}
	if err != nil {
		return err
	}
	return writerDiagnostic(writeAll(e.w, data))
}

// EncodeDocument writes a complete parsed document.
func (e *Encoder) EncodeDocument(doc *Document) error {
	if doc == nil {
		return encodingDiagnostic(&InvalidMarshalError{})
	}
	data, err := doc.marshalDocumentWithLimits(e.limits)
	if err != nil {
		return encodingDiagnostic(err)
	}
	data, err = reindentWithLimit(data, e.prefix, e.indent, normalizeLimits(e.limits).MaxOutputBytes)
	if err != nil {
		return encodingDiagnostic(err)
	}
	return writerDiagnostic(writeAll(e.w, data))
}

func validConstName(name string) bool {
	return validIdentifier(name) && !isReservedTypeName(name)
}

func validIdentifier(name string) bool {
	if name == "" {
		return false
	}
	// Lex "const <name> = null;" and require the exact token sequence
	// CONST, IDENT(name), ASSIGN. Reserved words (const, struct, type,
	// enum, default, true, false, null) and malformed spellings produce a
	// different sequence, so they are rejected and quoted when used as keys.
	tokens := lexer.ScanString("const " + name + " = null;")
	index := 0
	next := func() lexer.Token {
		for index < len(tokens) && tokens[index].Kind.IsTrivia() {
			index++
		}
		if index < len(tokens) {
			tok := tokens[index]
			index++
			return tok
		}
		return lexer.Token{Kind: lexer.KindEOF}
	}
	if tok := next(); tok.Kind != lexer.KindConst {
		return false
	}
	if tok := next(); tok.Kind != lexer.KindIdent || tok.Text != name {
		return false
	}
	return next().Kind == lexer.KindAssign
}

func reindent(data []byte, prefix, indent string) []byte {
	result, _ := reindentWithLimit(data, prefix, indent, -1)
	return result
}

func reindentWithLimit(data []byte, prefix, indent string, max int64) ([]byte, error) {
	if prefix == "" && indent == "    " {
		return data, nil
	}
	out := newOutputBuffer(max)
	for start := 0; start < len(data); {
		end := start + bytes.IndexByte(data[start:], '\n')
		if end == start-1 {
			end = len(data)
		} else {
			end++
		}
		line := data[start:end]
		content := line
		newline := []byte(nil)
		if len(content) != 0 && content[len(content)-1] == '\n' {
			content = content[:len(content)-1]
			newline = []byte{'\n'}
		}
		spaces := 0
		for spaces < len(content) && content[spaces] == ' ' {
			spaces++
		}
		depth := spaces / 4
		if _, err := out.WriteString(prefix); err != nil {
			return nil, err
		}
		for i := 0; i < depth; i++ {
			if _, err := out.WriteString(indent); err != nil {
				return nil, err
			}
		}
		if _, err := out.Write(content[spaces:]); err != nil {
			return nil, err
		}
		if _, err := out.Write(newline); err != nil {
			return nil, err
		}
		start = end
		if end == len(data) {
			break
		}
	}
	if err := out.Err(); err != nil {
		return nil, err
	}
	return append([]byte(nil), out.Bytes()...), nil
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

type marshalReference struct {
	kind reflect.Kind
	typ  reflect.Type
	ptr  uintptr
	len  int
	cap  int
}

type marshalState struct {
	active map[marshalReference]struct{}
	limits Limits
	budget *traversalBudget
}

func newMarshalStateWithLimits(limits Limits) *marshalState {
	limits = normalizeLimits(limits)
	return &marshalState{active: make(map[marshalReference]struct{}), limits: limits, budget: newTraversalBudget(limits)}
}

func (s *marshalState) enterValue() (func(), error) {
	if err := s.budget.enter(lexer.Position{}, "canonical encoding"); err != nil {
		return nil, &DiagnosticError{msg: err.Error(), code: CodeLimit, phase: PhaseEncoding, origin: "encoder", severity: SeverityError}
	}
	return s.budget.leave, nil
}

func marshalCycleDiagnostic() error {
	return &DiagnosticError{msg: "cannot marshal cyclic value", code: CodeCycle, phase: PhaseEncoding, origin: "encoder", severity: SeverityError}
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

func marshalTopLevel(rv reflect.Value, buf *outputBuffer, state *marshalState) error {
	switch rv.Kind() {
	case reflect.Struct:
		rt := rv.Type()
		declarations := exportedFieldCount(rt)
		if declarations > state.limits.MaxDeclarations {
			return encodingLimit("declaration limit exceeded")
		}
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
		if rv.Len() > state.limits.MaxMapEntries {
			return encodingLimit("maximum object entry count exceeded")
		}
		if rv.Len() > state.limits.MaxDeclarations {
			return encodingLimit("declaration limit exceeded")
		}
		if err := preflightReflectMapKeys(rv, state, true); err != nil {
			return err
		}
		if err := state.budget.chargeMap(lexer.Position{}, rv.Len(), PhaseEncoding); err != nil {
			return err
		}
		leave, err := state.enterReference(rv)
		if !err {
			return marshalCycleDiagnostic()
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

func exportedFieldCount(rt reflect.Type) int {
	count := 0
	for i := 0; i < rt.NumField(); i++ {
		if rt.Field(i).IsExported() {
			count++
		}
	}
	return count
}

func writeConst(name string, rv reflect.Value, buf *outputBuffer, state *marshalState) error {
	if len([]byte(name)) > state.limits.MaxIdentifierBytes {
		return encodingLimit("identifier length exceeds configured limit")
	}
	if !validConstName(name) {
		return fmt.Errorf("tlps: invalid const name %q", name)
	}
	if !rv.IsValid() {
		leave, err := state.enterValue()
		if err != nil {
			return err
		}
		defer leave()
		fmt.Fprintf(buf, "const %s = null;\n", name)
		return nil
	}
	// Handle null for pointer types
	if rv.Kind() == reflect.Pointer && rv.IsNil() {
		leave, err := state.enterValue()
		if err != nil {
			return err
		}
		defer leave()
		fmt.Fprintf(buf, "const %s = null;\n", name)
		return nil
	}

	// Handle null for interface types
	if rv.Kind() == reflect.Interface && rv.IsNil() {
		leave, err := state.enterValue()
		if err != nil {
			return err
		}
		defer leave()
		fmt.Fprintf(buf, "const %s = null;\n", name)
		return nil
	}
	for rv.Kind() == reflect.Interface && !rv.IsNil() {
		rv = rv.Elem()
	}

	// Unwrap pointers for non-null values
	for rv.Kind() == reflect.Pointer {
		if rv.IsNil() {
			leave, err := state.enterValue()
			if err != nil {
				return err
			}
			defer leave()
			fmt.Fprintf(buf, "const %s = null;\n", name)
			return nil
		}
		leave, ok := state.enterReference(rv)
		if !ok {
			return marshalCycleDiagnostic()
		}
		defer leave()
		rv = rv.Elem()
	}
	leaveValue, err := state.enterValue()
	if err != nil {
		return err
	}
	defer leaveValue()
	if number, ok := rv.Interface().(Number); ok {
		if !validNumberLexeme(string(number)) {
			return fmt.Errorf("tlps: invalid Number %q", number)
		}
		if err := numberLimitError(string(number), state.limits); err != nil {
			return encodingLimit("number digit or exponent limit exceeded")
		}
		fmt.Fprintf(buf, "const %s = %s;\n", name, number)
		return nil
	}

	switch rv.Kind() {
	case reflect.String:
		if err := checkStringLimit(rv.String(), state.limits); err != nil {
			return err
		}
		quoted, err := quoteCanonicalString(rv.String())
		if err != nil {
			return err
		}
		fmt.Fprintf(buf, "const %s = %s;\n", name, quoted)
	case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
		// Integers are marshaled as exact decimal number literals.
		literal := strconv.FormatInt(rv.Int(), 10)
		if err := checkNumberLimit(literal, state.limits); err != nil {
			return err
		}
		fmt.Fprintf(buf, "const %s = %s;\n", name, literal)
	case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
		literal := strconv.FormatUint(rv.Uint(), 10)
		if err := checkNumberLimit(literal, state.limits); err != nil {
			return err
		}
		fmt.Fprintf(buf, "const %s = %s;\n", name, literal)
	case reflect.Float32, reflect.Float64:
		if math.IsNaN(rv.Float()) || math.IsInf(rv.Float(), 0) {
			return fmt.Errorf("tlps: cannot marshal non-finite float")
		}
		bitSize := 64
		if rv.Kind() == reflect.Float32 {
			bitSize = 32
		}
		literal := strconv.FormatFloat(rv.Float(), 'f', -1, bitSize)
		if err := checkNumberLimit(literal, state.limits); err != nil {
			return err
		}
		fmt.Fprintf(buf, "const %s = %s;\n", name, literal)
	case reflect.Bool:
		fmt.Fprintf(buf, "const %s = %t;\n", name, rv.Bool())
	case reflect.Interface:
		return writeElement(rv, buf, state)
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

func writeSliceConst(name string, rv reflect.Value, buf *outputBuffer, state *marshalState) error {
	if err := state.budget.chargeArray(lexer.Position{}, rv.Len(), PhaseEncoding); err != nil {
		return err
	}
	leave, ok := state.enterReference(rv)
	if !ok {
		return marshalCycleDiagnostic()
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

func writeElement(rv reflect.Value, buf *outputBuffer, state *marshalState) error {
	if !rv.IsValid() {
		leave, err := state.enterValue()
		if err != nil {
			return err
		}
		defer leave()
		buf.WriteString("null")
		return nil
	}
	// Nulls and interface/pointer wrappers are not semantic value nodes.
	if rv.Kind() == reflect.Pointer && rv.IsNil() {
		leave, err := state.enterValue()
		if err != nil {
			return err
		}
		defer leave()
		buf.WriteString("null")
		return nil
	}
	if rv.Kind() == reflect.Interface && rv.IsNil() {
		leave, err := state.enterValue()
		if err != nil {
			return err
		}
		defer leave()
		buf.WriteString("null")
		return nil
	}

	for rv.Kind() == reflect.Pointer {
		if rv.IsNil() {
			buf.WriteString("null")
			return nil
		}
		leave, ok := state.enterReference(rv)
		if !ok {
			return marshalCycleDiagnostic()
		}
		defer leave()
		rv = rv.Elem()
	}
	for rv.Kind() == reflect.Interface {
		if rv.IsNil() {
			leave, err := state.enterValue()
			if err != nil {
				return err
			}
			defer leave()
			buf.WriteString("null")
			return nil
		}
		rv = rv.Elem()
	}
	leaveValue, err := state.enterValue()
	if err != nil {
		return err
	}
	defer leaveValue()
	if number, ok := rv.Interface().(Number); ok {
		if !validNumberLexeme(string(number)) {
			return fmt.Errorf("tlps: invalid Number %q", number)
		}
		if err := checkNumberLimit(string(number), state.limits); err != nil {
			return err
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
		if err := checkStringLimit(rv.String(), state.limits); err != nil {
			return err
		}
		quoted, err := quoteCanonicalString(rv.String())
		if err != nil {
			return err
		}
		buf.WriteString(quoted)
	case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
		literal := strconv.FormatInt(rv.Int(), 10)
		if err := checkNumberLimit(literal, state.limits); err != nil {
			return err
		}
		buf.WriteString(literal)
	case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
		literal := strconv.FormatUint(rv.Uint(), 10)
		if err := checkNumberLimit(literal, state.limits); err != nil {
			return err
		}
		buf.WriteString(literal)
	case reflect.Float32, reflect.Float64:
		if math.IsNaN(rv.Float()) || math.IsInf(rv.Float(), 0) {
			return fmt.Errorf("tlps: cannot marshal non-finite float")
		}
		bitSize := 64
		if rv.Kind() == reflect.Float32 {
			bitSize = 32
		}
		if rv.Float() == 0 {
			buf.WriteString("0")
			break
		}
		literal := strconv.FormatFloat(rv.Float(), 'f', -1, bitSize)
		if err := checkNumberLimit(literal, state.limits); err != nil {
			return err
		}
		buf.WriteString(literal)
	case reflect.Bool:
		buf.WriteString(strconv.FormatBool(rv.Bool()))
	case reflect.Slice:
		if err := state.budget.chargeArray(lexer.Position{}, rv.Len(), PhaseEncoding); err != nil {
			return err
		}
		leave, ok := state.enterReference(rv)
		if !ok {
			return marshalCycleDiagnostic()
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
		if err := state.budget.chargeArray(lexer.Position{}, rv.Len(), PhaseEncoding); err != nil {
			return err
		}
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

func writeStructConst(name string, rv reflect.Value, buf *outputBuffer, indent string, state *marshalState) error {
	fmt.Fprintf(buf, "const %s = {\n", name)
	if err := writeStructFields(rv, buf, indent+"    ", state); err != nil {
		return err
	}
	buf.WriteString(indent + "};\n")
	return nil
}

func writeInlineStruct(rv reflect.Value, buf *outputBuffer, indent string, state *marshalState) error {
	buf.WriteString("{\n")
	if err := writeStructFields(rv, buf, indent+"    ", state); err != nil {
		return err
	}
	buf.WriteString(indent + "}")
	return nil
}

func writeStructFields(rv reflect.Value, buf *outputBuffer, indent string, state *marshalState) error {
	rt := rv.Type()
	fieldCount := exportedFieldCount(rt)
	if err := state.budget.chargeStructFields(lexer.Position{}, fieldCount, PhaseEncoding); err != nil {
		return err
	}
	if err := state.budget.chargeMap(lexer.Position{}, fieldCount, PhaseEncoding); err != nil {
		return err
	}
	fieldNames := make([]string, 0, fieldCount)
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() {
			continue
		}
		name := fieldTagName(field)
		if name == "" {
			name = lowerCamelCase(field.Name)
		}
		fieldNames = append(fieldNames, name)
	}
	if err := state.budget.chargeKeys(lexer.Position{}, fieldNames, PhaseEncoding); err != nil {
		return err
	}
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
		if !utf8.ValidString(fName) {
			return &DiagnosticError{msg: "cannot encode invalid UTF-8 object key", code: CodeEncoding, phase: PhaseEncoding, severity: SeverityError}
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

func writeMapConst(name string, rv reflect.Value, buf *outputBuffer, indent string, state *marshalState) error {
	if rv.Type().Key().Kind() != reflect.String {
		return fmt.Errorf("tlps: map keys must be strings")
	}
	if rv.IsNil() {
		fmt.Fprintf(buf, "const %s = null;\n", name)
		return nil
	}
	if err := preflightReflectMapKeys(rv, state, false); err != nil {
		return err
	}
	if err := state.budget.chargeMap(lexer.Position{}, rv.Len(), PhaseEncoding); err != nil {
		return err
	}
	leave, ok := state.enterReference(rv)
	if !ok {
		return marshalCycleDiagnostic()
	}
	defer leave()
	fmt.Fprintf(buf, "const %s = {\n", name)
	if err := writeMapFields(rv, buf, indent+"    ", state); err != nil {
		return err
	}
	buf.WriteString(indent + "};\n")
	return nil
}

func preflightReflectMapKeys(rv reflect.Value, state *marshalState, topLevel bool) error {
	if rv.Len() > state.limits.MaxMapEntries {
		return encodingLimit("maximum object entry count exceeded")
	}
	var keyBytes int64
	iterator := rv.MapRange()
	for iterator.Next() {
		key := iterator.Key()
		if key.Kind() != reflect.String {
			return fmt.Errorf("tlps: map keys must be strings")
		}
		value := key.String()
		if !utf8.ValidString(value) {
			return &DiagnosticError{msg: "cannot encode invalid UTF-8 object key", code: CodeEncoding, phase: PhaseEncoding, severity: SeverityError}
		}
		length := int64(len([]byte(value)))
		if topLevel && length > int64(state.limits.MaxIdentifierBytes) {
			return encodingLimit("identifier length exceeds configured limit")
		}
		if length > int64(state.limits.MaxStringBytes) {
			return encodingLimit("object key length exceeds configured limit")
		}
		if keyBytes > state.limits.MaxKeyBytes-length {
			return encodingLimit("object key byte limit exceeded")
		}
		keyBytes += length
	}
	return nil
}

func writeInlineMap(rv reflect.Value, buf *outputBuffer, indent string, state *marshalState) error {
	if rv.Type().Key().Kind() != reflect.String {
		return fmt.Errorf("tlps: map keys must be strings")
	}
	if rv.IsNil() {
		buf.WriteString("null")
		return nil
	}
	if err := preflightReflectMapKeys(rv, state, false); err != nil {
		return err
	}
	if err := state.budget.chargeMap(lexer.Position{}, rv.Len(), PhaseEncoding); err != nil {
		return err
	}
	leave, ok := state.enterReference(rv)
	if !ok {
		return marshalCycleDiagnostic()
	}
	defer leave()
	buf.WriteString("{\n")
	if err := writeMapFields(rv, buf, indent+"    ", state); err != nil {
		return err
	}
	buf.WriteString(indent + "}")
	return nil
}

func writeMapFields(rv reflect.Value, buf *outputBuffer, indent string, state *marshalState) error {
	if err := preflightReflectMapKeys(rv, state, false); err != nil {
		return err
	}
	keys := rv.MapKeys()
	for _, key := range keys {
		if key.Kind() != reflect.String {
			return fmt.Errorf("tlps: map keys must be strings")
		}
	}
	sort.Slice(keys, func(i, j int) bool { return bytes.Compare([]byte(keys[i].String()), []byte(keys[j].String())) < 0 })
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
