package tlps

import (
	"bytes"
	"errors"
	"fmt"
	"reflect"
	"sort"
	"strings"

	"github.com/nathansandev/tlps/go/lexer"
	"github.com/nathansandev/tlps/go/token"
)

const maxFieldMapCacheSize = 128

// structDefinition holds the schema of a user-defined struct.
type structDefinition struct {
	name      string                // Struct name (e.g., "Weapon")
	defaults  map[string]*valueNode // Default values per field
	fieldPos  map[string]token.Position
	fields    []string // Fields in declaration order.
	fieldDefs map[string]*fieldDefinition
}

type fieldDefinition struct {
	name         string
	typ          *Type
	defaultValue *valueNode
	required     bool
	explicitType bool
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
	_, ok := d.fieldDefs[name]
	return ok
}

type valueKind uint8

const (
	valueNull valueKind = iota
	valueString
	valueNumber
	valueBool
	valueArray
	valueObject
)

// valueNode is the immutable parse tree retained by Document. Compound
// values can be shared by references, while every node and object key retains
// its source position for later typed-decoding diagnostics.
type valueNode struct {
	kind                  valueKind
	pos                   token.Position
	span                  SourceSpan
	stringVal             string
	numberVal             Number
	boolVal               bool
	array                 []*valueNode
	object                map[string]*valueNode
	keyPos                map[string]token.Position
	keyQuoted             map[string]bool
	objectKeys            []string
	absentFields          []string
	typ                   *Type
	declaredType          *Type
	dynamicType           *Type
	forced                bool
	extra                 bool
	absent                bool
	origin                string
	reference             string
	referenceTarget       *valueNode
	structName            string
	enumName              string
	enumMember            string
	unionBranch           string
	unionPath             []string
	unionDiscriminator    string
	unionDiscriminatorPos token.Position
	floatBits             uint64
	path                  string
	suppliedFields        map[string]bool
	defaultFields         map[string]*valueNode
}

type traversalError struct {
	pos   token.Position
	msg   string
	code  DiagnosticCode
	phase DiagnosticPhase
}

func tokenEndPosition(tok token.Token) token.Position {
	if tok.End != (token.Position{}) {
		return tok.End
	}
	return tok.Position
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
	limits          Limits
}

func newTraversalBudget(limits Limits) *traversalBudget {
	return &traversalBudget{limit: limits.MaxValueNodes, maxDepth: limits.MaxDepth, limits: limits}
}

func (b *traversalBudget) enter(pos token.Position, phase string) error {
	b.nodes++
	if b.nodes > b.limit {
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
	return nil
}

func (b *traversalBudget) leave() { b.depth-- }

func (b *traversalBudget) chargeValidation(pos token.Position) error {
	b.validationWork++
	if b.validationWork > b.limits.MaxValidationWork {
		return &traversalError{pos: pos, msg: "validation work limit exceeded", code: CodeValidationLimit, phase: PhaseValidation}
	}
	return nil
}

func (b *traversalBudget) chargeUnion(pos token.Position) error {
	b.unionWork++
	if b.unionWork > b.limits.MaxUnionWork {
		return &traversalError{pos: pos, msg: "union work limit exceeded", code: CodeUnionLimit, phase: PhaseValidation}
	}
	return nil
}

func (b *traversalBudget) chargeReference(pos token.Position) error {
	b.referenceWork++
	if b.referenceWork > b.limits.MaxConstReferenceWork {
		return &traversalError{pos: pos, msg: "constant reference work limit exceeded", code: CodeReferenceLimit, phase: PhaseResolution}
	}
	return nil
}

func (b *traversalBudget) chargeConversion(pos token.Position) error {
	b.conversionNodes++
	if b.conversionNodes > b.limits.MaxConversionNodes {
		return &traversalError{pos: pos, msg: "conversion node limit exceeded", code: CodeLimit, phase: PhaseConversion}
	}
	return nil
}

func phaseForTraversal(phase string) DiagnosticPhase {
	switch phase {
	case "parsing":
		return PhaseSyntax
	case "conversion":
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

func (m *converter) clone(v *valueNode) (any, error) {
	if v == nil {
		return nil, nil
	}
	if err := m.budget.enter(v.pos, "conversion"); err != nil {
		return nil, err
	}
	if err := m.budget.chargeConversion(v.pos); err != nil {
		m.budget.leave()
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

// decoder performs single-pass decoding: tokenize → validate → populate Go value.
type decoder struct {
	l                    *lexer.Lexer
	curToken             token.Token
	peekToken            token.Token
	errors               []decodeError
	diagnosticsTruncated bool
	tokenLimitReported   bool
	declared             map[string]bool
	declaredPositions    map[string]token.Position
	parsedConsts         map[string]*valueNode           // Parsed top-level constants.
	documentConsts       map[string]*valueNode           // Root values, retaining pointer sharing for references.
	constNames           []string                        // Top-level constants in source order.
	constPositions       map[string]token.Position       // Positions of top-level names.
	defaultName          string                          // Optional convenience selector.
	input                string                          // Original input for error context
	fieldMapCache        map[reflect.Type]map[string]int // Cache for struct field maps
	structDefs           *structRegistry                 // User-defined struct schemas
	limits               Limits
	declarations         int
	typeNodes            int
	tokens               int
	totalStructFields    int
	totalEnumMembers     int
	totalUnionBranches   int
	totalArrayEntries    int
	totalMapEntries      int
	budget               *traversalBudget
	converter            *converter
	declarationRecords   []*Declaration
	typeRegistry         map[string]*Type
	typeDepth            int
	valueDependencies    []string
	valueRefPos          token.Position
	unionWorkDepth       int
	currentPath          string
}

// newDecoder creates a single-pass decoder for the given input.
func newDecoder(input string) *decoder {
	l := lexer.New(input)
	d := &decoder{
		l:                 l,
		errors:            nil,
		declared:          make(map[string]bool),
		declaredPositions: make(map[string]token.Position),
		parsedConsts:      make(map[string]*valueNode),
		documentConsts:    make(map[string]*valueNode),
		constNames:        make([]string, 0),
		constPositions:    make(map[string]token.Position),
		input:             input,
		fieldMapCache:     make(map[reflect.Type]map[string]int),
		structDefs:        newStructRegistry(),
		typeRegistry:      make(map[string]*Type),
		limits:            DefaultLimits(),
	}
	d.budget = newTraversalBudget(d.limits)
	d.converter = &converter{budget: d.budget}
	d.nextToken()
	d.nextToken()
	return d
}

func (d *decoder) nextToken() {
	d.curToken = d.peekToken
	tok := d.l.NextToken()
	d.tokens++
	if d.tokens > d.limits.MaxTokens {
		if !d.tokenLimitReported {
			d.peekToken = token.Token{Type: token.ILLEGAL, Literal: "token limit exceeded", Position: tok.Position, End: tok.End}
			d.tokenLimitReported = true
		} else {
			d.peekToken = token.Token{Type: token.EOF, Position: tok.Position, End: tok.End}
		}
		return
	}
	d.peekToken = tok
}

// newDecodeError creates a decodeError with position, message, and extracted context.
func (d *decoder) newDecodeError(pos token.Position, format string, args ...any) *decodeError {
	message := fmt.Sprintf(format, args...)
	code, phase := inferDiagnosticMetadata(nil, message)
	return &decodeError{
		pos:      pos,
		span:     pointSpan(pos),
		msg:      message,
		context:  d.extractErrorContext(pos),
		code:     code,
		phase:    phase,
		path:     d.currentPath,
		severity: SeverityError,
	}
}

// newTaggedError creates a decodeError bound to a matching cause so callers can
// identify the error category with errors.Is. The human-readable format
// string and the surrounding context line are preserved exactly as in
// newDecodeError.
func (d *decoder) newTaggedError(pos token.Position, cause error, format string, args ...any) *decodeError {
	message := fmt.Sprintf(format, args...)
	code, phase := inferDiagnosticMetadata(cause, message)
	return &decodeError{
		pos:      pos,
		span:     pointSpan(pos),
		msg:      message,
		context:  d.extractErrorContext(pos),
		cause:    cause,
		code:     code,
		phase:    phase,
		path:     d.currentPath,
		severity: SeverityError,
	}
}

func (d *decoder) newValueError(value *valueNode, format string, args ...any) *decodeError {
	err := d.newDecodeError(valuePosition(value), format, args...)
	if value != nil {
		err.path = value.path
	}
	return err
}

func (d *decoder) newTaggedValueError(value *valueNode, cause error, format string, args ...any) *decodeError {
	err := d.newTaggedError(valuePosition(value), cause, format, args...)
	if value != nil {
		err.path = value.path
	}
	return err
}

func (d *decoder) addRelated(err *decodeError, pos token.Position, label string) *decodeError {
	if err == nil || len(err.related) >= d.limits.MaxRelatedSpans {
		return err
	}
	err.related = append(err.related, RelatedSpan{Span: pointSpan(pos), Label: label})
	return err
}

func setValuePaths(value *valueNode, path string) {
	if value == nil {
		return
	}
	value.path = path
	switch value.kind {
	case valueArray:
		for index, child := range value.array {
			setValuePaths(child, fmt.Sprintf("%s/%d", path, index))
		}
	case valueObject:
		for _, key := range value.objectKeys {
			setValuePaths(value.object[key], path+"/"+diagnosticPathSegment(key))
		}
	}
}

func diagnosticPathSegment(value string) string {
	value = strings.ReplaceAll(value, "~", "~0")
	return strings.ReplaceAll(value, "/", "~1")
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

	errorLine := strings.TrimSuffix(lines[pos.Line-1], "\r")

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
	if isLexerError(d.peekToken) {
		d.appendError(d.newDecodeError(d.peekToken.Position, "%s", d.peekToken.Literal))
		return false
	}
	d.appendError(d.newDecodeError(
		d.peekToken.Position,
		"expected %s, got %s",
		t,
		d.peekToken.Type,
	))
	return false
}

func (d *decoder) appendError(err error) {
	if err == nil {
		return
	}
	var diagnostic *decodeError
	if errors.As(err, &diagnostic) {
		if d.diagnosticsTruncated {
			return
		}
		if len(d.errors) >= d.limits.MaxDiagnostics {
			d.diagnosticsTruncated = true
			truncation := d.newDecodeError(diagnostic.pos, "diagnostic limit exceeded; further diagnostics were truncated")
			truncation.code = CodeDiagnosticTruncated
			truncation.phase = diagnostic.phase
			d.errors = append(d.errors, *truncation)
			return
		}
		d.errors = append(d.errors, *diagnostic)
		return
	}
	wrapped := d.newDecodeError(d.curToken.Position, "%s", err)
	d.appendError(wrapped)
}

func isLexerError(tok token.Token) bool {
	if tok.Type != token.ILLEGAL {
		return false
	}
	return strings.HasPrefix(tok.Literal, "unterminated ") || strings.HasPrefix(tok.Literal, "invalid ") || strings.HasPrefix(tok.Literal, "unknown escape") || strings.HasPrefix(tok.Literal, "truncated ") || strings.HasPrefix(tok.Literal, "non-ASCII ") || strings.HasPrefix(tok.Literal, "UTF-8 ") || strings.HasPrefix(tok.Literal, "NUL ")
}

// parseValue parses a literal value into the immutable value tree.
func (d *decoder) parseValue() (*valueNode, error) {
	if err := d.budget.enter(d.curToken.Position, "parsing"); err != nil {
		return nil, d.valueTraversalError(d.curToken.Position, err)
	}
	defer d.budget.leave()

	// Detect struct instantiation first: StructName{...}
	// This must be checked before map parsing so the schema is enforced.
	if structName := d.detectStructInstantiation(); structName != "" {
		return d.parseStructInstantiation(structName)
	}

	switch d.curToken.Type {
	case token.STRING:
		if len([]byte(d.curToken.Literal)) > d.limits.MaxStringBytes {
			return nil, d.newDecodeError(d.curToken.Position, "string length exceeds configured limit")
		}
		return &valueNode{kind: valueString, pos: d.curToken.Position, span: tokenSpan(d.curToken), stringVal: d.curToken.Literal}, nil
	case token.NUMBER:
		if !validNumberLexeme(d.curToken.Literal) {
			return nil, d.newDecodeError(d.curToken.Position, "invalid number literal %q", d.curToken.Literal)
		}
		if len(strings.ReplaceAll(d.curToken.Literal, "_", "")) > d.limits.MaxNumberDigits {
			return nil, d.newDecodeError(d.curToken.Position, "number digit limit exceeded")
		}
		return &valueNode{kind: valueNumber, pos: d.curToken.Position, span: tokenSpan(d.curToken), numberVal: Number(d.curToken.Literal)}, nil
	case token.BOOLEAN:
		return &valueNode{kind: valueBool, pos: d.curToken.Position, span: tokenSpan(d.curToken), boolVal: d.curToken.Literal == "true"}, nil
	case token.NULL:
		return &valueNode{kind: valueNull, pos: d.curToken.Position, span: tokenSpan(d.curToken)}, nil
	case token.LBRACK:
		return d.parseArrayValue()
	case token.LBRACE:
		return d.parseObjectValue()
	case token.IDENT:
		if value, ok := d.parsedConsts[d.curToken.Literal]; ok {
			if err := d.budget.chargeReference(d.curToken.Position); err != nil {
				return nil, d.valueTraversalError(d.curToken.Position, err)
			}
			d.valueDependencies = append(d.valueDependencies, d.curToken.Literal)
			d.valueRefPos = d.curToken.Position
			referenced := copyValueTree(value)
			if referenced.reference == "" {
				referenced.reference = d.curToken.Literal
			}
			if referenced.referenceTarget == nil {
				if value.referenceTarget != nil {
					referenced.referenceTarget = value.referenceTarget
				} else {
					referenced.referenceTarget = value
				}
			}
			return referenced, nil
		}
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
		if d.peekIs(token.BANG) {
			return nil, d.newTaggedError(d.curToken.Position, ErrUnknownStruct, "unknown struct type '%s'", d.curToken.Literal)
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

// parseArrayValue parses an array literal into value nodes.
func (d *decoder) parseArrayValue() (*valueNode, error) {
	arr := &valueNode{kind: valueArray, pos: d.curToken.Position, array: make([]*valueNode, 0, 4)}
	arr.span.Start = d.curToken.Position
	d.nextToken()

	if d.curToken.Type == token.RBRACK {
		arr.span.End = tokenEndPosition(d.curToken)
		return arr, nil
	}

	val, err := d.parseValue()
	if err != nil {
		return nil, err
	}
	if len(arr.array) >= d.limits.MaxArrayEntries || d.totalArrayEntries >= d.limits.MaxTotalArrayEntries {
		return nil, d.newDecodeError(d.curToken.Position, "array entry limit exceeded")
	}
	arr.array = append(arr.array, val)
	d.totalArrayEntries++

	for d.peekIs(token.COMMA) {
		d.nextToken()
		if d.peekIs(token.RBRACK) {
			break
		}
		d.nextToken()
		val, err := d.parseValue()
		if err != nil {
			return nil, err
		}
		if len(arr.array) >= d.limits.MaxArrayEntries || d.totalArrayEntries >= d.limits.MaxTotalArrayEntries {
			return nil, d.newDecodeError(d.curToken.Position, "array entry limit exceeded")
		}
		arr.array = append(arr.array, val)
		d.totalArrayEntries++
	}

	if !d.expectPeek(token.RBRACK) {
		return nil, d.allErrors()
	}
	arr.span.End = tokenEndPosition(d.curToken)

	return arr, nil
}

// parseObjectValue parses an object literal into value nodes.
func (d *decoder) parseObjectValue() (*valueNode, error) {
	m := &valueNode{
		kind:       valueObject,
		pos:        d.curToken.Position,
		object:     make(map[string]*valueNode, 4),
		keyPos:     make(map[string]token.Position, 4),
		keyQuoted:  make(map[string]bool, 4),
		objectKeys: make([]string, 0, 4),
	}
	m.span.Start = d.curToken.Position
	d.nextToken()

	if d.curToken.Type == token.RBRACE {
		m.span.End = tokenEndPosition(d.curToken)
		return m, nil
	}

	for {
		if d.curToken.Type == token.RBRACE {
			break
		}
		if d.curToken.Type != token.IDENT && d.curToken.Type != token.STRING {
			if isLexerError(d.curToken) {
				return nil, d.newDecodeError(d.curToken.Position, "%s", d.curToken.Literal)
			}
			return nil, d.newDecodeError(
				d.curToken.Position,
				"expected map key, got %s",
				d.curToken.Type,
			)
		}
		key := d.curToken.Literal
		keyPos := d.curToken.Position
		quotedKey := d.curToken.Type == token.STRING
		if len([]byte(key)) > d.limits.MaxStringBytes {
			return nil, d.newDecodeError(keyPos, "object key length exceeds configured limit")
		}

		if !d.expectPeek(token.COLON) {
			return nil, d.allErrors()
		}
		d.nextToken()

		val, err := d.parseValue()
		if err != nil {
			return nil, err
		}
		if _, exists := m.object[key]; exists {
			err := d.newTaggedError(keyPos, ErrDuplicateKey, "duplicate object key '%s'", key)
			return nil, d.addRelated(err, m.keyPos[key], "first key")
		}
		if len(m.object) >= d.limits.MaxMapEntries || d.totalMapEntries >= d.limits.MaxTotalMapEntries {
			return nil, d.newDecodeError(d.curToken.Position, "maximum object entry count exceeded")
		}
		m.object[key] = val
		m.keyPos[key] = keyPos
		m.keyQuoted[key] = quotedKey
		m.objectKeys = append(m.objectKeys, key)
		d.totalMapEntries++

		if d.peekIs(token.RBRACE) {
			d.nextToken()
			break
		}
		if !d.expectPeek(token.COMMA) {
			return nil, d.allErrors()
		}
		d.nextToken()
	}
	m.span.End = tokenEndPosition(d.curToken)

	return m, nil
}

// setNull sets a null value to the target field.
func (d *decoder) setNull(pos token.Position, rv reflect.Value) error {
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
		pos,
		"null cannot be assigned to %s (use pointer type like *%s for nullable fields)",
		rv.Type(), rv.Type(),
	)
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

// Unwrap makes the first deterministic diagnostic available to errors.Is.
func (e decodeErrors) Unwrap() error {
	ordered := e.ordered()
	if len(ordered) == 0 {
		return nil
	}
	return &ordered[0]
}

// allErrors returns all accumulated errors as a single error.
func (d *decoder) allErrors() error {
	if len(d.errors) == 0 {
		return d.newDecodeError(d.curToken.Position, "unknown parse error")
	}
	ordered := (decodeErrors(d.errors)).ordered()
	if len(ordered) == 1 {
		return &ordered[0]
	}
	return decodeErrors(ordered)
}

// curPos returns the current token position for error reporting.
func (d *decoder) curPos() token.Position {
	return d.curToken.Position
}

// fieldTagName returns the configuration key name for a struct field.
func fieldTagName(field reflect.StructField) string {
	return field.Tag.Get("tlps")
}

// resolveField returns the reflect.Value for a direct named field in a
// struct. Anonymous fields are structural fields in TLPS, so they are
// resolved by their own tag or generated name rather than by promotion.
func (d *decoder) resolveField(rv reflect.Value, name string) (reflect.Value, bool) {
	rt := rv.Type()
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() {
			continue
		}
		if tag := fieldTagName(field); tag != "" && tag == name {
			f := rv.Field(i)
			if f.CanSet() {
				return f, true
			}
		}
	}
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() || fieldTagName(field) != "" {
			continue
		}
		if field.Name == name || lowerCamelCase(field.Name) == name {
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
	buildDirectFieldMap(rt, m)

	// Prevent unbounded cache growth in long-running processes
	if len(d.fieldMapCache) < maxFieldMapCacheSize {
		d.fieldMapCache[rt] = m
	}

	return m
}

// buildDirectFieldMap maps only fields declared directly on rt. In
// particular, it does not construct promoted-field paths for anonymous
// fields, because TLPS represents those fields as nested objects.
func buildDirectFieldMap(rt reflect.Type, m map[string]int) {
	for i := 0; i < rt.NumField(); i++ {
		field := rt.Field(i)
		if !field.IsExported() {
			continue
		}

		if tag := fieldTagName(field); tag != "" {
			m[tag] = i
			continue
		}

		addGeneratedField(m, field.Name, i)
		addGeneratedField(m, lowerCamelCase(field.Name), i)
	}
}

func addGeneratedField(m map[string]int, name string, index int) {
	if _, exists := m[name]; !exists {
		m[name] = index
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

	// Strict form is Name{}, forced form is Name!{}. Trivia is removed by the
	// lexer, so no other token may intervene.
	if !d.peekIs(token.LBRACE) && !d.peekIs(token.BANG) {
		return ""
	}

	return structName
}

// parseStructInstantiation parses: StructName{field = value, field = value}
// The current token must be the struct name IDENT. On success, the returned
// value object contains the struct defaults merged with the user-provided
// overrides in definition order.
func (d *decoder) parseStructInstantiation(structName string) (*valueNode, error) {
	instantiationPos := d.curToken.Position
	def := d.structDefs.lookup(structName)
	if def == nil {
		return nil, d.newTaggedError(
			d.curToken.Position,
			ErrUnknownStruct,
			"unknown struct type '%s'",
			structName,
		)
	}

	forced := false
	if d.peekIs(token.BANG) {
		forced = true
		d.nextToken()
	}
	// Consume '{'
	if !d.expectPeek(token.LBRACE) {
		return nil, d.allErrors()
	}
	// Move into the body
	d.nextToken()

	// Start with the immutable struct defaults; user overrides merge on top.
	defaultCount := 0
	for _, value := range def.defaults {
		if value != nil {
			defaultCount++
		}
	}
	if defaultCount > d.limits.MaxMapEntries {
		return nil, d.newDecodeError(instantiationPos, "maximum object entry count exceeded")
	}
	result := &valueNode{
		kind:           valueObject,
		pos:            instantiationPos,
		object:         make(map[string]*valueNode, len(def.defaults)),
		keyPos:         make(map[string]token.Position, len(def.defaults)),
		keyQuoted:      make(map[string]bool, len(def.defaults)),
		objectKeys:     make([]string, 0, len(def.defaults)),
		forced:         forced,
		structName:     structName,
		origin:         "struct instantiation",
		suppliedFields: make(map[string]bool),
		defaultFields:  make(map[string]*valueNode, len(def.defaults)),
	}
	result.span.Start = instantiationPos
	seenFields := make(map[string]struct{})
	seenPositions := make(map[string]token.Position)
	for _, k := range def.fields {
		v := def.defaults[k]
		if v == nil {
			continue
		}
		result.object[k] = v
		result.defaultFields[k] = v
		result.keyPos[k] = def.fieldPos[k]
		result.keyQuoted[k] = false
		result.objectKeys = append(result.objectKeys, k)
	}

	// Parse field overrides. An empty body is a valid strict or forced
	// instantiation and still must satisfy required-field rules.
	if d.curToken.Type != token.RBRACE {
		for {
			// Expect field name
			if d.curToken.Type != token.IDENT && d.curToken.Type != token.STRING {
				if isLexerError(d.curToken) {
					return nil, d.newDecodeError(d.curToken.Position, "%s", d.curToken.Literal)
				}
				return nil, d.newDecodeError(
					d.curToken.Position,
					"expected field name in struct instantiation, got %s",
					d.curToken.Type,
				)
			}
			fieldName := d.curToken.Literal
			fieldPos := d.curToken.Position
			quotedField := d.curToken.Type == token.STRING
			if _, seen := seenFields[fieldName]; seen {
				err := d.newTaggedError(d.curToken.Position, ErrDuplicateField, "duplicate field '%s' in struct '%s'", fieldName, structName)
				return nil, d.addRelated(err, seenPositions[fieldName], "first field")
			}
			seenFields[fieldName] = struct{}{}
			seenPositions[fieldName] = fieldPos

			// Validate the field is defined in the struct schema
			if !def.hasField(fieldName) && !forced {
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
				return nil, d.allErrors()
			}
			d.nextToken() // move past '='

			// Parse the field value (recursively supports nested struct
			// instantiation, arrays, maps, and literals)
			value, err := d.parseValue()
			if err != nil {
				return nil, err
			}
			if field := def.fieldDefs[fieldName]; field != nil && field.typ != nil {
				value = copyValueTree(value)
				if err := d.validateValue(value, field.typ); err != nil {
					return nil, err
				}
				if !field.explicitType {
					value.declaredType = nil
				}
			}
			if !def.hasField(fieldName) {
				// Forced extras infer their precise type; empty extra
				// collections fail because no schema context exists.
				if err := d.inferValue(value); err != nil {
					return nil, err
				}
				value = shallowValue(value)
				value.extra = true
			}

			if _, exists := result.object[fieldName]; !exists {
				if len(result.object) >= d.limits.MaxMapEntries {
					return nil, d.newDecodeError(fieldPos, "maximum object entry count exceeded")
				}
				result.objectKeys = append(result.objectKeys, fieldName)
			}
			result.object[fieldName] = value
			result.suppliedFields[fieldName] = true
			result.keyPos[fieldName] = fieldPos
			result.keyQuoted[fieldName] = quotedField

			// Expect ',' (continuation) or '}' (end)
			if d.peekIs(token.RBRACE) {
				d.nextToken() // move to '}'
				break
			}
			if !d.expectPeek(token.COMMA) {
				return nil, d.allErrors()
			}
			d.nextToken() // move past ',' to the next field or '}'

			// Allow trailing comma
			if d.curToken.Type == token.RBRACE {
				break
			}
		}
	}
	result.span.End = tokenEndPosition(d.curToken)

	// Enforce required fields in schema order. Force admits unknown fields
	// only; it never waives required fields or converts absence to null.
	for _, name := range def.fields {
		field := def.fieldDefs[name]
		if field.required {
			if _, seen := seenFields[name]; !seen {
				return nil, d.newTaggedError(instantiationPos, ErrMissingRequiredField, "missing required field %q in struct %s", name, structName)
			}
		}
		if field.defaultValue == nil && effectiveOptional(field.typ) {
			if _, seen := seenFields[name]; !seen {
				result.absentFields = append(result.absentFields, name)
			}
		}
	}

	return result, nil
}

// parseStructDefinition parses a struct definition of the form:
//
//	struct Name { field = default; field = default }
//
// The current token must be the STRUCT keyword. On success, the definition is
// stored in d.structDefs.
func (d *decoder) parseStructDefinition() error {
	d.declarations++
	if d.declarations > d.limits.MaxDeclarations {
		return d.newDecodeError(d.curToken.Position, "declaration limit exceeded")
	}
	// Expect struct name (IDENT)
	if !d.expectPeek(token.IDENT) {
		return d.allErrors()
	}
	structName := d.curToken.Literal
	structPos := d.curToken.Position
	if isReservedTypeName(structName) {
		return d.newDecodeError(structPos, "struct name %q conflicts with a built-in type", structName)
	}
	if len([]byte(structName)) > d.limits.MaxIdentifierBytes {
		return d.newDecodeError(structPos, "struct name length exceeds configured limit")
	}

	// Reject duplicate struct definitions. The decoder is single-pass:
	// the first definition seen wins; any subsequent definition with
	// the same name is reported as a duplicate.
	if d.structDefs.lookup(structName) != nil {
		err := d.newTaggedError(
			d.curToken.Position,
			ErrDuplicateStructDefinition,
			"duplicate struct definition: '%s'",
			structName,
		)
		return d.addRelated(err, d.declaredPositions[structName], "first declaration")
	}

	// Check for conflict with an existing const
	if d.declared[structName] {
		err := d.newTaggedError(
			d.curToken.Position,
			ErrStructConstConflict,
			"struct name '%s' conflicts with existing const",
			structName,
		)
		return d.addRelated(err, d.declaredPositions[structName], "first declaration")
	}

	// Expect '{'
	if !d.expectPeek(token.LBRACE) {
		return d.allErrors()
	}
	structType := namedType(TypeStruct, structName, nil)
	d.typeRegistry[structName] = structType
	d.declared[structName] = true
	d.declaredPositions[structName] = structPos
	// The temporary type entry is visible only to the fields of this
	// declaration. A failed declaration publishes nothing: the type entry
	// and the reserved name are withdrawn so later declarations cannot
	// reference an invalid struct.
	published := false
	defer func() {
		if !published {
			delete(d.typeRegistry, structName)
			delete(d.declared, structName)
			delete(d.declaredPositions, structName)
		}
	}()
	d.valueDependencies = nil
	// Move into the body (current token = first token after '{')
	d.nextToken()

	def := &structDefinition{
		name:      structName,
		defaults:  make(map[string]*valueNode),
		fieldPos:  make(map[string]token.Position),
		fields:    make([]string, 0),
		fieldDefs: make(map[string]*fieldDefinition),
	}

	// Empty struct body: { }
	if d.curToken.Type == token.RBRACE {
		d.structDefs.add(def)
		d.addDeclaration(&Declaration{kind: DeclarationStruct, name: structName, span: SourceSpan{Start: structPos, End: tokenEndPosition(d.curToken)}, structDef: def, inferredType: structType, dependencies: append([]string(nil), d.valueDependencies...)})
		published = true
		return nil
	}

	// Parse field definitions
	for d.curToken.Type != token.RBRACE {
		if len(def.fields) >= d.limits.MaxStructFields {
			return d.newDecodeError(d.curToken.Position, "struct field limit exceeded")
		}
		// Expect field name
		if d.curToken.Type != token.IDENT {
			if isLexerError(d.curToken) {
				return d.newDecodeError(d.curToken.Position, "%s", d.curToken.Literal)
			}
			return d.newDecodeError(
				d.curToken.Position,
				"expected field name in struct definition, got %s",
				d.curToken.Type,
			)
		}
		fieldName := d.curToken.Literal
		fieldPos := d.curToken.Position
		if len([]byte(fieldName)) > d.limits.MaxIdentifierBytes {
			return d.newDecodeError(fieldPos, "struct field name length exceeds configured limit")
		}

		// Check for duplicate field name
		if def.hasField(fieldName) {
			err := d.newTaggedError(
				d.curToken.Position,
				ErrDuplicateField,
				"duplicate field '%s' in struct '%s'",
				fieldName,
				structName,
			)
			return d.addRelated(err, def.fieldPos[fieldName], "first field")
		}

		var fieldType *Type
		explicitType := false
		if d.peekIs(token.COLON) {
			explicitType = true
			d.nextToken()
			if !d.advanceTypeStart() {
				return d.allErrors()
			}
			var err error
			fieldType, err = d.parseTypeExpression()
			if err != nil {
				return err
			}
			if err := d.validateUnionShape(fieldType); err != nil {
				return err
			}
		} else if !d.peekIs(token.ASSIGN) {
			return d.newDecodeError(d.peekToken.Position, "expected ':' with type or '=' with default after struct field")
		}
		var defaultValue *valueNode
		if d.peekIs(token.ASSIGN) {
			if fieldType != nil && effectiveOptional(fieldType) {
				return d.newTaggedError(fieldPos, ErrInvalidOptionalDefault, "optional field %q cannot have a default", fieldName)
			}
			d.nextToken()
			d.nextToken()
			var err error
			defaultValue, err = d.parseValue()
			if err != nil {
				return err
			}
			if fieldType != nil {
				defaultValue = copyValueTree(defaultValue)
				if err := d.validateValue(defaultValue, fieldType); err != nil {
					return err
				}
			} else {
				if err := d.inferValue(defaultValue); err != nil {
					return err
				}
				fieldType = defaultValue.typ
			}
		} else {
			if fieldType == nil {
				return d.newDecodeError(fieldPos, "struct field must have a type or default")
			}
			if fieldType.kind == TypeOptional {
				// optional is meaningful as a field presence rule, not as a
				// value category. It is retained on the field type.
			}
		}
		if fieldType != nil && fieldType.kind == TypeOptional && fieldType.args[0].kind == TypeOptional {
			return d.newTaggedError(fieldPos, ErrInvalidOptional, "optional cannot contain optional")
		}
		if fieldType != nil && invalidOptionalNested(fieldType) {
			return d.newTaggedError(fieldPos, ErrInvalidOptional, "optional may only be the outermost type of a struct field")
		}
		if fieldType != nil && unguardedSelfReference(fieldType, structName) {
			return d.newTaggedError(fieldPos, ErrUnguardedRecursion, "unguarded self-reference to struct %s in field %q", structName, fieldName)
		}
		def.defaults[fieldName] = defaultValue
		def.fieldPos[fieldName] = fieldPos
		def.fields = append(def.fields, fieldName)
		d.totalStructFields++
		if d.totalStructFields > d.limits.MaxTotalStructFields {
			return d.newDecodeError(fieldPos, "total struct field limit exceeded")
		}
		def.fieldDefs[fieldName] = &fieldDefinition{name: fieldName, typ: fieldType, defaultValue: defaultValue, required: defaultValue == nil && !effectiveOptional(fieldType), explicitType: explicitType}

		// Expect ';' (continuation) or '}' (end of definition)
		if d.peekIs(token.SEMICOLON) {
			d.nextToken() // move to ';'
			d.nextToken() // move past ';' to next field or '}'
		} else if d.peekIs(token.RBRACE) {
			d.nextToken() // move to '}'
			break
		} else if d.peekIs(token.IDENT) {
			// Semicolons are optional. A following identifier begins the
			// next field because a field production is complete here.
			d.nextToken()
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
	d.addDeclaration(&Declaration{kind: DeclarationStruct, name: structName, span: SourceSpan{Start: structPos, End: tokenEndPosition(d.curToken)}, structDef: def, inferredType: structType, dependencies: append([]string(nil), d.valueDependencies...)})
	published = true
	return nil
}

// parseConstToMap parses a const declaration and stores it in parsedConsts map.
func (d *decoder) parseConstToMap() error {
	d.declarations++
	if d.declarations > d.limits.MaxDeclarations {
		return d.newDecodeError(d.curToken.Position, "declaration limit exceeded")
	}
	if !d.expectPeek(token.IDENT) {
		return d.allErrors()
	}
	name := d.curToken.Literal
	namePos := d.curToken.Position
	if len([]byte(name)) > d.limits.MaxIdentifierBytes {
		return d.newDecodeError(namePos, "const name length exceeds configured limit")
	}
	if isReservedTypeName(name) {
		return d.newDecodeError(namePos, "const name %q conflicts with a built-in type", name)
	}

	// If a struct with this name was declared earlier, surface a
	// name-conflict error rather than the generic "duplicate" message.
	if d.structDefs.lookup(name) != nil {
		err := d.newTaggedError(
			d.curToken.Position,
			ErrStructConstConflict,
			"const name '%s' conflicts with existing struct definition",
			name,
		)
		return d.addRelated(err, d.declaredPositions[name], "first declaration")
	}

	if d.declared[name] {
		err := d.newTaggedError(
			d.curToken.Position,
			ErrDuplicateDeclaration,
			"duplicate const declaration: %s",
			name,
		)
		return d.addRelated(err, d.declaredPositions[name], "first declaration")
	}
	d.declared[name] = true
	d.declaredPositions[name] = namePos

	d.valueDependencies = nil
	var declaredType *Type
	var inferredType *Type
	if d.peekIs(token.COLON) {
		d.nextToken()
		if !d.advanceTypeStart() {
			return d.allErrors()
		}
		var err error
		declaredType, err = d.parseTypeExpression()
		if err != nil {
			return err
		}
		if err := d.validateUnionShape(declaredType); err != nil {
			return err
		}
		if effectiveOptional(declaredType) {
			return d.newTaggedError(namePos, ErrInvalidOptional, "optional type is only valid for struct fields")
		}
		if invalidOptionalNested(declaredType) {
			return d.newTaggedError(namePos, ErrInvalidOptional, "optional may only be the outermost type of a struct field")
		}
	}
	if !d.expectPeek(token.ASSIGN) {
		return d.allErrors()
	}
	d.nextToken()

	valueStartPos := d.curToken.Position
	value, err := d.parseValue()
	if err != nil {
		return err
	}
	setValuePaths(value, "/values/"+diagnosticPathSegment(name))
	// A value expression that begins with a reference token is a direct
	// const reference. Its reference-site position is retained on the
	// declaration record without mutating the shared referenced node.
	var refPos token.Position
	if d.valueRefPos == valueStartPos {
		refPos = valueStartPos
	}
	if declaredType != nil {
		if err := d.inferValue(value); err != nil && value.kind != valueArray && value.kind != valueObject {
			return err
		}
		inferredType = value.typ
		value = copyValueTree(value)
		if err := d.validateValue(value, declaredType); err != nil {
			return err
		}
	} else if err := d.inferValue(value); err != nil {
		return err
	} else {
		inferredType = value.typ
	}

	if declaredType != nil {
		inferredType = value.typ
	}
	d.parsedConsts[name] = value
	rootValue := value
	if declaredType == nil && value.referenceTarget != nil {
		rootValue = value.referenceTarget
	}
	d.documentConsts[name] = rootValue
	d.constPositions[name] = namePos
	d.constNames = append(d.constNames, name)
	d.addConstDeclaration(name, namePos, declaredType, inferredType, value, refPos)
	if len(d.declarationRecords) > 0 {
		d.declarationRecords[len(d.declarationRecords)-1].dependencies = append([]string(nil), d.valueDependencies...)
	}
	return nil
}

// parseDefault parses the final convenience selector: default <name>.
func (d *decoder) parseDefault() error {
	d.declarations++
	if d.declarations > d.limits.MaxDeclarations {
		return d.newDecodeError(d.curToken.Position, "declaration limit exceeded")
	}
	if d.defaultName != "" {
		return d.newDecodeError(d.curToken.Position, "duplicate default declaration")
	}
	if !d.expectPeek(token.IDENT) {
		return d.allErrors()
	}

	targetName := d.curToken.Literal
	if len([]byte(targetName)) > d.limits.MaxIdentifierBytes {
		return d.newDecodeError(d.curToken.Position, "default name length exceeds configured limit")
	}
	if _, exists := d.parsedConsts[targetName]; !exists {
		return d.newDecodeError(d.curToken.Position, "default target '%s' must refer to an earlier const", targetName)
	}
	d.defaultName = targetName
	d.addDeclaration(&Declaration{kind: DeclarationDefault, name: targetName, span: SourceSpan{Start: d.curToken.Position, End: tokenEndPosition(d.curToken)}, dependencies: []string{targetName}})
	return nil
}

// setGoValue sets a value node into a reflect.Value target. Compound
// values are converted only when the destination is a generic interface.
func (d *decoder) setGoValue(value *valueNode, rv reflect.Value) error {
	previousPath := d.currentPath
	if value != nil {
		d.currentPath = value.path
	}
	defer func() { d.currentPath = previousPath }()
	if value == nil || value.kind == valueNull {
		if value != nil {
			if err := d.budget.enter(value.pos, "typed decoding"); err != nil {
				return d.valueTraversalError(value.pos, err)
			}
			d.budget.leave()
		}
		return d.setNull(valuePosition(value), rv)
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
				return d.newDecodeError(value.pos, "cannot decode into nil interface %s", rv.Type())
			}
			rv = rv.Elem()
			continue
		}
		break
	}
	if !rv.CanSet() {
		return d.newDecodeError(value.pos, "cannot set an unexported field")
	}
	if err := d.budget.enter(value.pos, "typed decoding"); err != nil {
		return d.valueTraversalError(value.pos, err)
	}
	defer d.budget.leave()

	switch value.kind {
	case valueString:
		return d.setString(value.pos, rv, value.stringVal)
	case valueNumber:
		return d.setNumber(value.pos, rv, value.numberVal)
	case valueBool:
		return d.setBool(value.pos, rv, value.boolVal)
	case valueArray:
		return d.setSlice(value.pos, rv, value.array)
	case valueObject:
		return d.setMapValue(value, rv)
	default:
		return d.newDecodeError(value.pos, "unsupported value kind %d", value.kind)
	}
}

func (d *decoder) valueTraversalError(fallback token.Position, err error) error {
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
			severity: SeverityError,
		}
	}
	return d.newDecodeError(pos, "%s", err)
}

func valuePosition(value *valueNode) token.Position {
	if value == nil {
		return token.Position{}
	}
	return value.pos
}

func (d *decoder) setNumber(pos token.Position, rv reflect.Value, value Number) error {
	if rv.Type() == reflect.TypeOf(Number("")) {
		rv.SetString(string(value))
		return nil
	}
	switch rv.Kind() {
	case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
		parsed, err := value.Int64()
		if err != nil || rv.OverflowInt(parsed) {
			return d.newDecodeError(pos, "number %q does not fit in %s", value, rv.Type())
		}
		rv.SetInt(parsed)
		return nil
	case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
		parsed, err := value.Uint64()
		if err != nil || rv.OverflowUint(parsed) {
			return d.newDecodeError(pos, "number %q does not fit in %s", value, rv.Type())
		}
		rv.SetUint(parsed)
		return nil
	case reflect.Float32, reflect.Float64:
		parsed, err := value.Float64()
		if err != nil || rv.OverflowFloat(parsed) {
			return d.newDecodeError(pos, "number %q does not fit in %s", value, rv.Type())
		}
		if parsed == 0 {
			parsed = 0
		}
		rv.SetFloat(parsed)
		return nil
	default:
		return d.newDecodeError(pos, "number cannot be assigned to %s", rv.Type())
	}
}

func (d *decoder) setString(pos token.Position, rv reflect.Value, v string) error {
	if rv.Type() == reflect.TypeOf(Number("")) {
		return d.newDecodeError(pos, "cannot set string into %s", rv.Type())
	}
	if rv.Kind() == reflect.String {
		rv.SetString(v)
		return nil
	}
	return d.newDecodeError(pos, "cannot set string into %s", rv.Type())
}

func (d *decoder) setBool(pos token.Position, rv reflect.Value, v bool) error {
	if rv.Kind() == reflect.Bool {
		rv.SetBool(v)
		return nil
	}
	return d.newDecodeError(pos, "cannot set boolean into %s", rv.Type())
}

func (d *decoder) setSlice(pos token.Position, rv reflect.Value, v []*valueNode) error {
	if rv.Kind() == reflect.Slice {
		return d.setSliceAppend(rv, v)
	}
	if rv.Kind() == reflect.Array {
		return d.setFixedArray(pos, rv, v)
	}
	return d.newDecodeError(pos, "cannot set array into %s", rv.Type())
}

func (d *decoder) setSliceAppend(rv reflect.Value, v []*valueNode) error {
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

func (d *decoder) setFixedArray(pos token.Position, rv reflect.Value, v []*valueNode) error {
	elemType := rv.Type().Elem()

	for i, elem := range v {
		if i >= rv.Len() {
			return d.newDecodeError(pos, "array length %d exceeds capacity %d", len(v), rv.Len())
		}
		elemVal := reflect.New(elemType).Elem()
		if err := d.setGoValue(elem, elemVal); err != nil {
			return err
		}
		rv.Index(i).Set(elemVal)
	}

	return nil
}

func (d *decoder) setMapValue(v *valueNode, rv reflect.Value) error {
	if rv.Kind() == reflect.Struct {
		return d.mapToStruct(rv, v)
	}
	if rv.Kind() == reflect.Map {
		return d.mapToMap(rv, v)
	}
	return d.newDecodeError(v.pos, "cannot set map into %s", rv.Type())
}

func (d *decoder) mapToStruct(rv reflect.Value, v *valueNode) error {
	rt := rv.Type()
	fieldMap := d.buildFieldMapFromType(rt)

	for _, key := range v.objectKeys {
		val := v.object[key]
		if idx, ok := fieldMap[key]; ok {
			field := rv.Field(idx)
			if field.CanSet() {
				if err := d.setGoValue(val, field); err != nil {
					return err
				}
			}
		} else {
			err := d.newTaggedError(v.keyPos[key], ErrUnknownField, "field '%s' does not exist in %s", key, rt)
			err.path = v.path + "/" + diagnosticPathSegment(key)
			return err
		}
	}

	return nil
}

func (d *decoder) mapToMap(rv reflect.Value, v *valueNode) error {
	if rv.Type().Key().Kind() != reflect.String {
		return d.newDecodeError(v.pos, "map key type must be string")
	}
	if rv.IsNil() {
		rv.Set(reflect.MakeMap(rv.Type()))
	}

	elemType := rv.Type().Elem()

	for _, key := range v.objectKeys {
		val := v.object[key]
		mapKey := reflect.ValueOf(key).Convert(rv.Type().Key())

		if elemType.Kind() == reflect.Interface {
			if elemType.NumMethod() != 0 {
				return d.newDecodeError(val.pos, "cannot decode into an interface with methods %s", elemType)
			}
			converted, err := d.converter.clone(val)
			if err != nil {
				return d.valueTraversalError(val.pos, err)
			}
			if converted == nil {
				rv.SetMapIndex(mapKey, reflect.Zero(elemType))
			} else {
				rv.SetMapIndex(mapKey, reflect.ValueOf(converted))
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
