package tlps

import (
	"fmt"
	"io"
	"os"
	"reflect"

	"github.com/nathansandev/tlps/go/lexer"
	"github.com/nathansandev/tlps/go/token"
)

// Document is the parsed TLPS document root. Every top-level const is a
// named child of the root. A default declaration only selects the value used
// by DecodeDefault; it never changes the root or named values.
type Document struct {
	source       string
	names        []string
	values       map[string]*valueNode
	positions    map[string]token.Position
	defaultName  string
	limits       Limits
	declarations []*Declaration
	schema       *Schema
}

// Parse parses a complete TLPS document.
func Parse(data []byte) (*Document, error) {
	return ParseWithLimits(data, DefaultLimits())
}

// ParseWithLimits parses a document using explicit resource limits.
func ParseWithLimits(data []byte, limits Limits) (*Document, error) {
	limits = normalizeLimits(limits)
	if int64(len(data)) > limits.MaxInputBytes {
		return nil, inputLimitDiagnostic()
	}
	d := newDecoder(string(data))
	d.limits = limits
	// newDecoder primes the token lookahead using default limits. Re-prime it
	// after installing caller limits so token accounting is operation-scoped.
	d.l = lexer.New(d.input)
	d.curToken = token.Token{}
	d.peekToken = token.Token{}
	d.tokens = 0
	d.tokenLimitReported = false
	d.nextToken()
	d.nextToken()
	d.budget = newTraversalBudget(limits)
	d.converter = &converter{budget: d.budget}
	return d.parseDocument()
}

// ParseFile reads and parses a TLPS document.
func ParseFile(path string) (*Document, error) {
	return ParseFileWithLimits(path, DefaultLimits())
}

// ParseFileWithLimits reads and parses a TLPS document without allocating a
// buffer larger than the configured input limit.
func ParseFileWithLimits(path string, limits Limits) (*Document, error) {
	limits = normalizeLimits(limits)
	file, err := os.Open(path)
	if err != nil {
		return nil, fmt.Errorf("tlps: %w", err)
	}
	defer file.Close()
	data, err := io.ReadAll(io.LimitReader(file, limitedReadSize(limits.MaxInputBytes)))
	if err != nil {
		return nil, fmt.Errorf("tlps: %w", err)
	}
	if int64(len(data)) > limits.MaxInputBytes {
		return nil, inputLimitDiagnostic()
	}
	return ParseWithLimits(data, limits)
}

func (d *decoder) parseDocument() (*Document, error) {
	for d.curToken.Type != token.EOF {
		if d.defaultName != "" {
			return nil, d.newDecodeError(d.curToken.Position, "default declaration must be the final statement")
		}

		switch d.curToken.Type {
		case token.CONST:
			if err := d.parseConstToMap(); err != nil {
				return nil, err
			}
		case token.STRUCT:
			if err := d.parseStructDefinition(); err != nil {
				return nil, err
			}
		case token.TYPE:
			if err := d.parseTypeDeclaration(); err != nil {
				return nil, err
			}
		case token.ENUM:
			if err := d.parseEnumDeclaration(); err != nil {
				return nil, err
			}
		case token.DEFAULT:
			if err := d.parseDefault(); err != nil {
				return nil, err
			}
		default:
			if d.curToken.Type == token.ILLEGAL && d.curToken.Literal != "" {
				return nil, d.newDecodeError(d.curToken.Position, "%s", d.curToken.Literal)
			}
			return nil, d.newDecodeError(d.curToken.Position, "expected const, struct, type, enum, or default declaration, got %s", d.curToken.Type)
		}

		if d.peekIs(token.SEMICOLON) {
			d.nextToken()
		}
		d.nextToken()
	}

	if len(d.errors) != 0 {
		return nil, d.allErrors()
	}

	return &Document{
		source:       d.input,
		names:        append([]string(nil), d.constNames...),
		values:       d.documentConsts,
		positions:    d.constPositions,
		defaultName:  d.defaultName,
		limits:       d.limits,
		declarations: append([]*Declaration(nil), d.declarationRecords...),
		schema:       &Schema{declarations: append([]*Declaration(nil), d.declarationRecords...), types: cloneTypes(d.typeRegistry)},
	}, nil
}

// Declarations returns immutable top-level records in source order.
func (d *Document) Declarations() []*Declaration {
	if d == nil {
		return nil
	}
	return append([]*Declaration(nil), d.declarations...)
}

// Schema returns the retained immutable schema catalog.
func (d *Document) Schema() *Schema {
	if d == nil {
		return nil
	}
	return d.schema
}

// Value returns an immutable view of a named top-level constant.
func (d *Document) Value(name string) *Value {
	if d == nil {
		return nil
	}
	for _, declaration := range d.declarations {
		if declaration.kind == DeclarationConst && declaration.name == name {
			return declaration.Value()
		}
	}
	return nil
}

// Root returns an immutable view of the implicit data root containing every
// top-level constant and no schema declarations.
func (d *Document) Root() *Value {
	if d == nil {
		return nil
	}
	node := &valueNode{kind: valueObject, object: make(map[string]*valueNode, len(d.names)), keyPos: make(map[string]token.Position, len(d.names)), keyQuoted: make(map[string]bool, len(d.names)), objectKeys: append([]string(nil), d.names...), typ: compositeType(TypeMap, BuiltinType("any")), origin: "document root"}
	for _, name := range d.names {
		if view := d.Value(name); view != nil {
			node.object[name] = view.node
		}
		node.keyPos[name] = d.positions[name]
		node.keyQuoted[name] = false
	}
	return &Value{node: node}
}

// Equal compares the ordered declarations, constants, and default selector
// using typed semantic equality. Source formatting, spans, and reference
// positions are not value semantics, but the complete retained schema data
// (struct fields and defaults, enum members, alias and union targets) is
// compared, so identity loss cannot pass as equality.
func (d *Document) Equal(other *Document) bool {
	if d == nil || other == nil {
		return d == other
	}
	if d.defaultName != other.defaultName || len(d.names) != len(other.names) {
		return false
	}
	if len(d.declarations) != len(other.declarations) {
		return false
	}
	for i, declaration := range d.declarations {
		if !declarationEqual(declaration, other.declarations[i]) {
			return false
		}
	}
	for i, name := range d.names {
		if name != other.names[i] || !equalTypedValue(d.values[name], other.values[name]) {
			return false
		}
	}
	return true
}

func cloneTypes(types map[string]*Type) map[string]*Type {
	result := make(map[string]*Type, len(types))
	for name, typ := range types {
		result[name] = typ
	}
	return result
}

// Names returns the top-level const names in source order.
func (d *Document) Names() []string {
	if d == nil {
		return nil
	}
	return append([]string(nil), d.names...)
}

// Source returns a copy of the original source text when the document was
// parsed from text. It is useful for preserving schema declarations because
// the legacy value-only Marshal API intentionally remains unchanged.
func (d *Document) Source() string {
	if d == nil {
		return ""
	}
	return d.source
}

// Has reports whether name is a top-level const.
func (d *Document) Has(name string) bool {
	if d == nil {
		return false
	}
	_, ok := d.values[name]
	return ok
}

// DefaultName returns the optional default selector.
func (d *Document) DefaultName() (string, bool) {
	if d == nil || d.defaultName == "" {
		return "", false
	}
	return d.defaultName, true
}

// Decode decodes the complete implicit root into v.
func (d *Document) Decode(v any) error {
	rv, err := destination(v)
	if err != nil {
		return err
	}
	worker := newDecoder(d.source)
	worker.limits = d.limits
	worker.budget = newTraversalBudget(d.limits)
	worker.converter = &converter{budget: worker.budget}
	if rv.Kind() == reflect.Struct {
		for _, name := range d.names {
			field, ok := worker.resolveField(rv, name)
			if !ok {
				return worker.newTaggedError(d.positions[name], ErrUnknownField, "top-level const '%s' has no matching field in %s", name, rv.Type())
			}
			if err := worker.setGoValue(d.values[name], field); err != nil {
				return err
			}
		}
		return nil
	}
	if rv.Kind() != reflect.Map || rv.Type().Key().Kind() != reflect.String {
		return worker.newDecodeError(worker.curPos(), "can only decode the root to a struct or map with string keys, got %s", rv.Kind())
	}
	if rv.IsNil() {
		rv.Set(reflect.MakeMap(rv.Type()))
	}
	for _, name := range d.names {
		if err := setMapEntry(worker, rv, name, d.values[name]); err != nil {
			return err
		}
	}
	return nil
}

// DecodeNamed decodes one named root child into v.
func (d *Document) DecodeNamed(name string, v any) error {
	value, ok := d.values[name]
	if !ok {
		return fmt.Errorf("tlps: named value %q not found", name)
	}
	rv, err := destination(v)
	if err != nil {
		return err
	}
	worker := newDecoder(d.source)
	worker.limits = d.limits
	worker.budget = newTraversalBudget(d.limits)
	worker.converter = &converter{budget: worker.budget}
	return worker.setGoValue(value, rv)
}

// DecodeDefault decodes the selected default root child into v.
func (d *Document) DecodeDefault(v any) error {
	if d == nil || d.defaultName == "" {
		return fmt.Errorf("tlps: document has no default value")
	}
	return d.DecodeNamed(d.defaultName, v)
}

func destination(v any) (reflect.Value, error) {
	rv := reflect.ValueOf(v)
	if rv.Kind() != reflect.Pointer || rv.IsNil() {
		return reflect.Value{}, &InvalidUnmarshalError{Type: reflect.TypeOf(v)}
	}
	return rv.Elem(), nil
}

func setMapEntry(d *decoder, rv reflect.Value, key string, value *valueNode) error {
	mapKey := reflect.ValueOf(key).Convert(rv.Type().Key())
	if rv.Type().Elem().Kind() == reflect.Interface {
		if rv.Type().Elem().NumMethod() != 0 {
			return d.newDecodeError(valuePosition(value), "cannot decode into an interface with methods %s", rv.Type().Elem())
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
	mapValue := reflect.New(rv.Type().Elem()).Elem()
	if err := d.setGoValue(value, mapValue); err != nil {
		return err
	}
	rv.SetMapIndex(mapKey, mapValue)
	return nil
}
