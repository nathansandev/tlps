package tlps

import (
	"bytes"
	"fmt"
	"strings"
	"unicode/utf8"

	"github.com/nathansandev/tlps/go/ast"
	"github.com/nathansandev/tlps/go/lexer"
	"github.com/nathansandev/tlps/go/parser"
	"github.com/nathansandev/tlps/go/resolver"
)

// resolvePipeline is the root publication seam for the parser, unresolved AST,
// semantic resolver, and root-owned immutable records.
func resolvePipeline(source []byte, limits Limits) (*Document, error) {
	return resolvePipelineWithInputCheck(source, limits, true)
}

func resolvePipelineWithInputCheck(source []byte, limits Limits, checkInput bool) (*Document, error) {
	limits = normalizeLimits(limits)
	if checkInput && int64(len(source)) > limits.MaxInputBytes {
		return nil, inputLimitDiagnostic()
	}

	tokens, err := scanTokensWithLimit(source, limits.MaxTokens)
	if err != nil {
		return nil, err
	}
	tree := parser.ParseTokensWithDiagnosticLimit(source, tokens, limits.MaxDiagnostics)
	astDocument, err := ast.BuildWithDiagnosticLimit(tree, limits.MaxDiagnostics)
	if err != nil {
		return nil, newLayeredDiagnosticError(source, []resolverDiagnostic{{
			message: err.Error(),
			phase:   resolver.PhaseSyntax,
			kind:    resolver.DiagMalformed,
		}})
	}

	semantic, err := resolver.Resolve(astDocument, adaptResolverLimits(limits))
	if err != nil {
		if semantic != nil && len(semantic.Diagnostics) > 0 {
			return nil, newLayeredDiagnosticError(source, resolverDiagnostics(semantic.Diagnostics))
		}
		return nil, newLayeredDiagnosticError(source, []resolverDiagnostic{{
			message: err.Error(),
			phase:   resolver.PhaseResolution,
			kind:    resolver.DiagMalformed,
		}})
	}
	if semantic == nil {
		return nil, newLayeredDiagnosticError(source, []resolverDiagnostic{{
			message: "resolver returned no result",
			phase:   resolver.PhaseResolution,
			kind:    resolver.DiagMalformed,
		}})
	}

	// publishResolverResult copies the complete semantic graph into root-owned
	// records. No stage graph is reachable from the returned Document.
	return publishResolverResult(source, limits, semantic), nil
}

func scanTokensWithLimit(source []byte, limit int) ([]lexer.Token, error) {
	scanner := lexer.NewScanner(source)
	var tokens []lexer.Token
	for {
		token := scanner.Next()
		if len(tokens) >= limit {
			return nil, tokenLimitDiagnostic(source, token.StartPos)
		}
		tokens = append(tokens, token)
		if token.Kind == lexer.KindEOF {
			return tokens, nil
		}
	}
}

func tokenLimitDiagnostic(source []byte, position lexer.Position) error {
	return &DiagnosticError{
		pos:      position,
		span:     SourceSpan{Start: position, End: position},
		msg:      "token limit exceeded",
		context:  rootErrorContext(source, position),
		code:     CodeTokenLimit,
		phase:    PhaseSyntax,
		severity: SeverityError,
	}
}

// resolvePipelineString is the string-source counterpart used by root-side
// parity tests and later internal callers.
func resolvePipelineString(source string, limits Limits) (*Document, error) {
	return resolvePipeline([]byte(source), limits)
}

func adaptResolverLimits(limits Limits) resolver.Limits {
	// Input is checked by resolvePipeline before stage allocation. Output,
	// token-stream, and reflection-conversion budgets remain root-owned; this
	// adapter intentionally exposes only the resolver's existing semantic
	// subset and does not expand the public limits contract.
	return resolver.Limits{
		MaxDepth:              limits.MaxDepth,
		MaxTypeDepth:          limits.MaxTypeDepth,
		MaxTypeNodes:          limits.MaxTypeNodes,
		MaxDeclarations:       limits.MaxDeclarations,
		MaxIdentifierBytes:    limits.MaxIdentifierBytes,
		MaxStructFields:       limits.MaxStructFields,
		MaxMapEntries:         limits.MaxMapEntries,
		MaxArrayEntries:       limits.MaxArrayEntries,
		MaxStringBytes:        limits.MaxStringBytes,
		MaxKeyBytes:           limits.MaxKeyBytes,
		MaxValueNodes:         limits.MaxValueNodes,
		MaxEnumMembers:        limits.MaxEnumMembers,
		MaxUnionBranches:      limits.MaxUnionBranches,
		MaxTotalStructFields:  limits.MaxTotalStructFields,
		MaxTotalEnumMembers:   limits.MaxTotalEnumMembers,
		MaxTotalUnionBranches: limits.MaxTotalUnionBranches,
		MaxTotalArrayEntries:  limits.MaxTotalArrayEntries,
		MaxTotalMapEntries:    limits.MaxTotalMapEntries,
		MaxConstReferenceWork: limits.MaxConstReferenceWork,
		MaxValidationWork:     limits.MaxValidationWork,
		MaxUnionWork:          limits.MaxUnionWork,
		MaxDiagnostics:        limits.MaxDiagnostics,
		MaxRelatedSpans:       limits.MaxRelatedSpans,
		MaxNumberDigits:       limits.MaxNumberDigits,
		MaxNumberExponent:     limits.MaxNumberExponent,
	}
}

type rootMaterializer struct {
	source []byte

	types   map[*resolver.TypeRecord]*Type
	values  map[*resolver.Value]*valueRecord
	structs map[*resolver.StructRecord]*structDefinition
	enums   map[*resolver.EnumRecord]*enumDefinition
}

func newRootMaterializer(source []byte) *rootMaterializer {
	return &rootMaterializer{
		source:  source,
		types:   make(map[*resolver.TypeRecord]*Type),
		values:  make(map[*resolver.Value]*valueRecord),
		structs: make(map[*resolver.StructRecord]*structDefinition),
		enums:   make(map[*resolver.EnumRecord]*enumDefinition),
	}
}

func publishResolverResult(source []byte, limits Limits, result *resolver.Result) *Document {
	m := newRootMaterializer(source)

	types := make(map[string]*Type, len(result.Types))
	for name, typ := range result.Types {
		types[name] = m.typeOf(typ)
	}

	values := make(map[string]*valueRecord, len(result.Values))
	for name, value := range result.Values {
		materialized := m.valueOf(value)
		// The Document map exposes the ultimate immutable root record for
		// an untyped direct reference, while the declaration retains reference
		// site metadata through its own value record.
		if value != nil && value.DeclaredType == nil && value.ReferenceTarget != nil {
			materialized = m.valueOf(value.ReferenceTarget)
		}
		values[name] = materialized
	}

	declarations := make([]*Declaration, 0, len(result.Declarations))
	positions := make(map[string]lexer.Position, len(result.Names))
	for _, record := range result.Declarations {
		if record == nil {
			continue
		}
		declaration := &Declaration{
			kind:         declarationKind(record.Kind),
			name:         record.Name,
			index:        record.Index,
			span:         m.span(record.Span),
			dependencies: append([]string(nil), record.Dependencies...),
			declaredType: m.typeOf(record.DeclaredType),
			inferredType: m.typeOf(record.InferredType),
			value:        m.valueOf(record.Value),
			refPos:       m.position(record.ReferencePos),
			alias:        m.typeOf(record.Alias),
			structDef:    m.structOf(record.Struct),
			enum:         m.enumOf(record.Enum),
		}
		declarations = append(declarations, declaration)
		if declaration.kind == DeclarationConst && declaration.name != "" {
			positions[declaration.name] = m.span(record.NameSpan).Start
		}
	}

	names := append([]string(nil), result.Names...)
	for _, name := range names {
		if _, ok := positions[name]; ok {
			continue
		}
		if value := values[name]; value != nil {
			positions[name] = value.pos
		}
	}

	return &Document{
		source:       string(source),
		names:        names,
		values:       values,
		positions:    positions,
		defaultName:  result.DefaultName,
		limits:       limits,
		declarations: declarations,
		schema:       &Schema{declarations: append([]*Declaration(nil), declarations...), types: types},
	}
}

func declarationKind(kind string) DeclarationKind {
	switch kind {
	case string(DeclarationConst):
		return DeclarationConst
	case string(DeclarationStruct):
		return DeclarationStruct
	case string(DeclarationType):
		return DeclarationType
	case string(DeclarationEnum):
		return DeclarationEnum
	case string(DeclarationDefault):
		return DeclarationDefault
	default:
		return DeclarationKind(kind)
	}
}

func (m *rootMaterializer) typeOf(source *resolver.TypeRecord) *Type {
	if source == nil {
		return nil
	}
	if result := m.types[source]; result != nil {
		return result
	}
	if builtin := BuiltinType(string(source.Kind)); builtin != nil && source.Name == "" {
		m.types[source] = builtin
		return builtin
	}

	result := &Type{
		kind:                  TypeKind(source.Kind),
		name:                  source.Name,
		mixed:                 source.Mixed,
		requiresDiscriminator: source.RequiresDiscriminator,
		identity:              source.Identity,
	}
	if result.identity == "" {
		result.identity = sourceIdentity(source)
	}
	// Memoize before descending so recursive nominal types point back to the
	// same root Type allocation.
	m.types[source] = result

	result.args = make([]*Type, len(source.Args))
	for i, arg := range source.Args {
		result.args[i] = m.typeOf(arg)
	}
	result.branches = make([]*Type, len(source.Branches))
	for i, branch := range source.Branches {
		result.branches[i] = m.typeOf(branch)
	}
	result.underlying = m.typeOf(source.Underlying)
	if result.underlying == nil && source.Alias != nil {
		result.underlying = m.typeOf(source.Alias)
	}
	if source.Struct != nil {
		m.structOf(source.Struct)
	}
	if source.Enum != nil {
		result.enum = m.enumOf(source.Enum)
	}
	return result
}

func sourceIdentity(source *resolver.TypeRecord) string {
	if source == nil {
		return ""
	}
	if source.Name != "" {
		return string(source.Kind) + ":" + source.Name
	}
	parts := make([]string, len(source.Args))
	for i, arg := range source.Args {
		if arg != nil {
			parts[i] = arg.Identity
		}
	}
	return string(source.Kind) + "<" + strings.Join(parts, ",") + ">"
}

func (m *rootMaterializer) structOf(source *resolver.StructRecord) *structDefinition {
	if source == nil {
		return nil
	}
	if result := m.structs[source]; result != nil {
		return result
	}
	result := &structDefinition{
		name:     source.Name,
		fieldPos: make(map[string]lexer.Position, len(source.Fields)),
		fields:   make([]string, 0, len(source.Fields)),
		fieldDefs: make(map[string]*fieldDefinition, len(source.Fields)),
		defaults: make(map[string]*valueRecord),
	}
	m.structs[source] = result
	for _, field := range source.Fields {
		if field == nil {
			continue
		}
		value := m.valueOf(field.Default)
		definition := &fieldDefinition{
			name:         field.Name,
			typ:          m.typeOf(field.Type),
			defaultValue: value,
			required:     field.Required,
			explicitType: field.ExplicitType,
		}
		result.fields = append(result.fields, field.Name)
		result.fieldDefs[field.Name] = definition
		result.fieldPos[field.Name] = m.span(field.NameSpan).Start
		if value != nil {
			result.defaults[field.Name] = value
		}
	}
	return result
}

func (m *rootMaterializer) enumOf(source *resolver.EnumRecord) *enumDefinition {
	if source == nil {
		return nil
	}
	if result := m.enums[source]; result != nil {
		return result
	}
	result := &enumDefinition{name: source.Name}
	m.enums[source] = result
	result.underlying = m.typeOf(source.Underlying)
	result.members = make([]enumMember, 0, len(source.Members))
	for _, member := range source.Members {
		if member == nil {
			continue
		}
		result.members = append(result.members, enumMember{
			name:  member.Name,
			value: m.valueOf(member.Value),
			pos:   m.span(member.NameSpan).Start,
		})
	}
	return result
}

// materializeValuePath publishes resolver value paths into the document model.
// Const-relative paths receive the document's /values/ root, while schema-rooted
// /types/ paths remain unchanged.
func materializeValuePath(path string) string {
	if path == "" {
		return ""
	}
	if strings.HasPrefix(path, "/values/") || strings.HasPrefix(path, "/types/") {
		return path
	}
	return "/values/" + path
}

func materializeDiagnosticPath(_ []byte, diagnostic resolverDiagnostic) string {
	return materializeValuePath(diagnostic.path)
}

func (m *rootMaterializer) valueOf(source *resolver.Value) *valueRecord {
	if source == nil {
		return nil
	}
	if result := m.values[source]; result != nil {
		return result
	}
	result := &valueRecord{
		kind:                  valueKind(sourceCategory(source.Category)),
		pos:                   m.position(source.Pos),
		span:                  m.span(source.Span),
		stringVal:             source.String,
		numberVal:             Number(source.RawNumber),
		boolVal:               source.Bool,
		absentFields:          append([]string(nil), source.AbsentFields...),
		typ:                   m.typeOf(source.Type),
		declaredType:          m.typeOf(source.DeclaredType),
		dynamicType:           m.typeOf(source.DynamicType),
		forced:                source.Forced,
		extra:                 source.Extra,
		absent:                source.Absent || source.State == resolver.StateAbsent,
		origin:                source.Origin,
		reference:             source.Reference,
		structName:            source.StructName,
		enumName:              source.EnumName,
		enumMember:            source.EnumMember,
		unionBranch:           source.UnionBranch,
		unionPath:             append([]string(nil), source.UnionPath...),
		unionDiscriminator:    source.Discriminator,
		unionDiscriminatorPos: m.position(source.DiscriminatorPos),
		floatBits:             source.FloatBits,
		path:                  materializeValuePath(source.Path),
	}
	// Memoize before descending to preserve any shared resolver value graph.
	m.values[source] = result

	result.array = make([]*valueRecord, len(source.Children))
	for i, child := range source.Children {
		result.array[i] = m.valueOf(child)
	}
	result.object = make(map[string]*valueRecord, len(source.Entries))
	result.keyPos = make(map[string]lexer.Position, len(source.Entries))
	result.keySpan = make(map[string]SourceSpan, len(source.Entries))
	result.keyQuoted = make(map[string]bool, len(source.Entries))
	result.objectKeys = append([]string(nil), source.Keys...)
	if len(result.objectKeys) == 0 && len(source.Entries) != 0 {
		result.objectKeys = make([]string, 0, len(source.Entries))
	}
	for _, entry := range source.Entries {
		if entry == nil {
			continue
		}
		if !containsString(result.objectKeys, entry.Key) {
			result.objectKeys = append(result.objectKeys, entry.Key)
		}
		result.object[entry.Key] = m.valueOf(entry.Value)
		result.keyPos[entry.Key] = m.span(entry.KeySpan).Start
		result.keySpan[entry.Key] = m.span(entry.KeySpan)
		result.keyQuoted[entry.Key] = entry.Quoted
	}
	if source.QuotedKeys != nil {
		for key, quoted := range source.QuotedKeys {
			result.keyQuoted[key] = quoted
		}
	}
	if source.KeySpans != nil {
		for key, span := range source.KeySpans {
			result.keyPos[key] = m.span(span).Start
			result.keySpan[key] = m.span(span)
		}
	}
	result.suppliedFields = copyBoolMap(source.SuppliedFields)
	result.defaultFields = make(map[string]*valueRecord, len(source.DefaultFields))
	for key, value := range source.DefaultFields {
		result.defaultFields[key] = m.valueOf(value)
	}
	result.referenceTarget = m.valueOf(source.ReferenceTarget)
	return result
}

func sourceCategory(category resolver.ValueCategory) valueKind {
	switch category {
	case resolver.CategoryNull:
		return valueNull
	case resolver.CategoryString:
		return valueString
	case resolver.CategoryNumber:
		return valueNumber
	case resolver.CategoryBool:
		return valueBool
	case resolver.CategoryArray:
		return valueArray
	case resolver.CategoryObject:
		return valueObject
	default:
		return valueNull
	}
}

func containsString(values []string, want string) bool {
	for _, value := range values {
		if value == want {
			return true
		}
	}
	return false
}

func copyBoolMap(source map[string]bool) map[string]bool {
	if source == nil {
		return nil
	}
	result := make(map[string]bool, len(source))
	for key, value := range source {
		result[key] = value
	}
	return result
}

func (m *rootMaterializer) position(position lexer.Position) lexer.Position {
	if position.Line > 0 {
		return lexer.Position{Line: position.Line, Column: position.Column, Offset: position.Offset}
	}
	return lexer.Position{}
}

func (m *rootMaterializer) span(span lexer.Span) SourceSpan {
	return SourceSpan{Start: m.positionAt(span.Start), End: m.positionAt(span.End)}
}

func (m *rootMaterializer) positionAt(offset int) lexer.Position {
	if offset < 0 {
		offset = 0
	}
	if offset > len(m.source) {
		offset = len(m.source)
	}
	position := lexer.Position{Line: 1, Column: 1, Offset: offset}
	for index := 0; index < offset; {
		if m.source[index] == '\n' {
			position.Line++
			position.Column = 1
			index++
			continue
		}
		if m.source[index] >= 0x80 {
			_, size := utf8.DecodeRune(m.source[index:])
			if size > 1 && index+size <= offset {
				index += size
				position.Column++
				continue
			}
		}
		index++
		position.Column++
	}
	return position
}

type resolverDiagnostic struct {
	kind     resolver.DiagnosticKind
	phase    resolver.Phase
	severity resolver.Severity
	message  string
	code     DiagnosticCode
	origin   string
	span     lexer.Span
	pos      lexer.Position
	path     string
	related  []resolver.RelatedSpan
}

func resolverDiagnostics(source []resolver.Diagnostic) []resolverDiagnostic {
	result := make([]resolverDiagnostic, 0, len(source))
	type diagnosticKey struct {
		kind    resolver.DiagnosticKind
		phase   resolver.Phase
		message string
		span    lexer.Span
		path    string
		code    string
	}
	seen := make(map[diagnosticKey]bool, len(source))
	for _, diagnostic := range source {
		key := diagnosticKey{kind: diagnostic.Kind, phase: diagnostic.Phase, message: diagnostic.Message, span: diagnostic.Span, path: diagnostic.Path, code: diagnostic.Code}
		if seen[key] {
			continue
		}
		seen[key] = true
		result = append(result, resolverDiagnostic{
			kind:     diagnostic.Kind,
			phase:    diagnostic.Phase,
			severity: diagnostic.Severity,
			message:  diagnostic.Message,
			code:     DiagnosticCode(diagnostic.Code),
			origin:   diagnostic.Origin,
			span:     diagnostic.Span,
			pos:      diagnostic.Pos,
			path:     diagnostic.Path,
			related:  append([]resolver.RelatedSpan(nil), diagnostic.Related...),
		})
	}
	return result
}

type layeredDiagnosticsError struct {
	errors      []*DiagnosticError
	diagnostics []Diagnostic
	primary     *DiagnosticError
}

func newLayeredDiagnosticError(source []byte, sourceDiagnostics []resolverDiagnostic) error {
	if len(sourceDiagnostics) == 0 {
		return nil
	}
	errors := make([]*DiagnosticError, 0, len(sourceDiagnostics))
	diagnostics := make([]Diagnostic, 0, len(sourceDiagnostics))
	primaryIndex := preferredDiagnosticIndex(sourceDiagnostics)
	var primary *DiagnosticError
	for index, sourceDiagnostic := range sourceDiagnostics {
		diagnosticError := rootDiagnosticError(source, sourceDiagnostic)
		errors = append(errors, diagnosticError)
		diagnostics = append(diagnostics, diagnosticError.Diagnostic())
		if index == primaryIndex {
			primary = diagnosticError
		}
	}
	return &layeredDiagnosticsError{errors: errors, diagnostics: diagnostics, primary: primary}
}

// preferredDiagnosticIndex preserves discovery order while retaining the
// observed Go primary-selection preference for the single diagnostic view.
func preferredDiagnosticIndex(diagnostics []resolverDiagnostic) int {
	primary := -1
	priority := -1
	for index, diagnostic := range diagnostics {
		if diagnostic.kind == resolver.DiagDiagnosticTruncated || diagnostic.code == CodeDiagnosticTruncated {
			continue
		}
		candidatePriority := diagnosticPriority(diagnostic)
		if primary < 0 || candidatePriority > priority {
			primary = index
			priority = candidatePriority
		}
	}
	if primary >= 0 {
		return primary
	}
	if len(diagnostics) != 0 {
		return 0
	}
	return -1
}

func diagnosticPriority(diagnostic resolverDiagnostic) int {
	switch diagnostic.code {
	case CodeBOM, CodeNUL, CodeNonASCIIIdentifier, CodeInvalidUTF8:
		return 100
	case CodeInvalidStringUTF8, CodeUnterminatedString, CodeUnterminatedComment,
		CodeUnescapedControl, CodeTruncatedEscape, CodeTruncatedNumericEscape,
		CodeInvalidNumericEscape, CodeNonScalarEscape, CodeUnknownEscape:
		return 90
	case CodeInvalidNumber, CodeInvalidObjectKey:
		return 80
	case CodeInvalidValue:
		return 30
	case CodeSyntax:
		return 20
	}
	lower := strings.ToLower(diagnostic.message)
	switch {
	case strings.Contains(lower, "byte order mark"),
		strings.Contains(lower, "non-ascii identifier"),
		strings.Contains(lower, "nul character"),
		strings.Contains(lower, "invalid utf-8"):
		return 100
	case isStringLexicalMessage(lower):
		return 90
	case strings.Contains(lower, "invalid number literal"),
		strings.Contains(lower, "illegal character"):
		// Prefer the scanner byte rejection over recovery "expected" notes so
		// fixtures such as nullable-suffix and leading '+'/'.' point at the
		// offending character.
		return 80
	case strings.Contains(lower, "expected "):
		return 20
	case strings.HasPrefix(lower, "missing "):
		return 10
	default:
		return 50
	}
}

func (e *layeredDiagnosticsError) Error() string {
	if e == nil || len(e.errors) == 0 {
		return "tlps: <nil diagnostic>"
	}
	if len(e.errors) == 1 {
		return e.errors[0].Error()
	}
	var out bytes.Buffer
	fmt.Fprintf(&out, "tlps: %d errors encountered during parsing:\n", len(e.errors))
	for i, diagnostic := range e.errors {
		if i > 0 {
			out.WriteByte('\n')
		}
		fmt.Fprintf(&out, "  [%d] %s", i+1, diagnostic.Error())
	}
	return out.String()
}

func (e *layeredDiagnosticsError) Diagnostics() []Diagnostic {
	if e == nil {
		return nil
	}
	return copyDiagnostics(e.diagnostics)
}

func (e *layeredDiagnosticsError) primaryDiagnostic() (Diagnostic, bool) {
	if e == nil || e.primary == nil {
		return Diagnostic{}, false
	}
	return e.primary.Diagnostic(), true
}

func (e *layeredDiagnosticsError) Unwrap() []error {
	if e == nil {
		return nil
	}
	result := make([]error, len(e.errors))
	for i, diagnostic := range e.errors {
		result[i] = diagnostic
	}
	return result
}

func rootDiagnosticError(source []byte, diagnostic resolverDiagnostic) *DiagnosticError {
	diagnostic = adaptLegacyDiagnostic(source, diagnostic)
	start := rootPositionAt(source, diagnostic.span.Start)
	if diagnostic.pos.Line > 0 {
		start = lexer.Position{Line: diagnostic.pos.Line, Column: diagnostic.pos.Column, Offset: diagnostic.pos.Offset}
	}
	end := rootPositionAt(source, diagnostic.span.End)
	span := SourceSpan{Start: start, End: end}
	if diagnostic.span.End == diagnostic.span.Start {
		span.End = start
	}
	message := rootDiagnosticMessage(source, diagnostic)
	metadataDiagnostic := diagnostic
	metadataDiagnostic.message = message
	code, phase, cause := resolverDiagnosticMetadata(metadataDiagnostic)
	related := make([]RelatedSpan, 0, len(diagnostic.related))
	for _, relation := range diagnostic.related {
		related = append(related, RelatedSpan{
			Span:  SourceSpan{Start: rootPositionAt(source, relation.Span.Start), End: rootPositionAt(source, relation.Span.End)},
			Label: relation.Label,
		})
	}
	return &DiagnosticError{
		pos:      start,
		span:     span,
		msg:      message,
		context:  rootErrorContext(source, start),
		cause:    cause,
		code:     code,
		phase:    phase,
		path:     materializeDiagnosticPath(source, diagnostic),
		origin:   diagnostic.origin,
		related:  related,
		severity: SeverityError,
	}
}

// rootDiagnosticMessage adapts stage diagnostics to the established root
// error vocabulary. The resolver kind and the machine-readable metadata stay
// structured, while the rendered message remains compatible with the public
// parser contract and the shared fixture classifier.
func rootDiagnosticMessage(source []byte, diagnostic resolverDiagnostic) string {
	message := diagnostic.message
	switch diagnostic.kind {
	case resolver.DiagUnknownName:
		kind, literal := rootLegacyToken(source, diagnostic.span)
		if kind == "" {
			kind = "IDENT"
		}
		return fmt.Sprintf("expected literal value, got %s (%q)", strings.ToLower(kind), literal)
	case resolver.DiagInvalidDefault, resolver.DiagDefaultNotFinal:
		return "default declaration must be the final declaration"
	case resolver.DiagMalformed:
		return rootLegacyMalformedMessage(source, diagnostic)
	}
	return message
}

func rootLegacyMalformedMessage(source []byte, diagnostic resolverDiagnostic) string {
	message := diagnostic.message
	lower := strings.ToLower(message)
	// Leading '+' and '.' are rejected by the scanner as illegal bytes, but the
	// language treats them as invalid number lexemes (numbers may only use a
	// leading '-'). Rewrite to the legacy vocabulary so public codes stay TLPS1014.
	if strings.Contains(lower, "illegal character") {
		if msg, ok := rootLegacyInvalidNumberStartMessage(source, diagnostic.span); ok {
			return msg
		}
	}
	if strings.Contains(lower, "expected value") {
		return rootLegacyLiteralMessage(source, diagnostic.span)
	}
	if strings.Contains(lower, "expected ',' between object") ||
		strings.Contains(lower, "expected ',' between array") ||
		strings.Contains(lower, "expected ',' between struct") {
		return rootLegacyExpectedTokenMessage(source, diagnostic.span, ",")
	}
	if strings.Contains(lower, "keyword is not a valid bare object key") {
		return rootLegacyObjectKeyMessage(source, diagnostic.span)
	}
	if strings.Contains(lower, "expected object entry") {
		return rootLegacyObjectKeyMessage(source, diagnostic.span)
	}
	if strings.Contains(lower, "expected struct entry") {
		kind, _ := rootLegacyToken(source, diagnostic.span)
		return fmt.Sprintf("expected field name in struct instantiation, got %s", kind)
	}
	if strings.Contains(lower, "expected struct field") {
		kind, _ := rootLegacyToken(source, diagnostic.span)
		return fmt.Sprintf("expected field name in struct definition, got %s", kind)
	}
	if strings.Contains(lower, "expected enum member") {
		kind, _ := rootLegacyToken(source, diagnostic.span)
		return fmt.Sprintf("expected enum member name, got %s", kind)
	}
	if strings.Contains(lower, "expected declaration") {
		kind, _ := rootLegacyToken(source, diagnostic.span)
		return fmt.Sprintf("expected const, struct, type, enum, or default declaration, got %s", kind)
	}
	if strings.HasPrefix(lower, "missing ") {
		expected := strings.TrimSpace(diagnostic.message[len("missing "):])
		if expected != "" {
			// Parser missing leaves use lexer.Kind.String() spellings (IDENT, =, {, ...).
			// Rewrite them to the legacy "expected X, got Y" form so the shared
			// fixture classifier maps them to invalid-declaration.
			return rootLegacyExpectedTokenMessage(source, diagnostic.span, expected)
		}
	}
	return message
}

func rootLegacyLiteralMessage(source []byte, span lexer.Span) string {
	if msg, ok := rootLegacyInvalidNumberStartMessage(source, span); ok {
		return msg
	}
	kind, literal := rootLegacyToken(source, span)
	return fmt.Sprintf("expected literal value, got %s (%q)", strings.ToLower(kind), literal)
}

// rootLegacyInvalidNumberStartMessage maps scanner-illegal '+' and '.' at a
// value position to the legacy invalid-number diagnostic form.
func rootLegacyInvalidNumberStartMessage(source []byte, span lexer.Span) (string, bool) {
	kind, literal := rootLegacyToken(source, span)
	if kind != "ILLEGAL" {
		return "", false
	}
	if literal != "+" && literal != "." {
		return "", false
	}
	return fmt.Sprintf("expected literal value, got illegal (%q)", literal), true
}

func rootLegacyObjectKeyMessage(source []byte, span lexer.Span) string {
	kind, _ := rootLegacyToken(source, span)
	return fmt.Sprintf("expected map key, got %s", kind)
}

func rootLegacyExpectedTokenMessage(source []byte, span lexer.Span, expected string) string {
	kind, _ := rootLegacyToken(source, span)
	return fmt.Sprintf("expected %s, got %s", expected, kind)
}

// rootLegacyToken returns the old token spelling and source literal for the
// significant token covered by span. It intentionally handles only the
// portable token vocabulary, leaving the stage lexer as the source of truth
// for actual scanning and spans.
func rootLegacyToken(source []byte, span lexer.Span) (kind, literal string) {
	start := span.Start
	if start < 0 {
		start = 0
	}
	if start > len(source) {
		start = len(source)
	}
	end := span.End
	if end < start {
		end = start
	}
	if end == start && start < len(source) {
		end = start + 1
	}
	if end > len(source) {
		end = len(source)
	}
	raw := source[start:end]
	for len(raw) > 0 && (raw[0] == ' ' || raw[0] == '\t' || raw[0] == '\r' || raw[0] == '\n') {
		raw = raw[1:]
	}
	if len(raw) == 0 {
		return "EOF", ""
	}

	if isRootASCIIIdentStart(raw[0]) {
		end := 1
		for end < len(raw) && isRootASCIIIdentContinue(raw[end]) {
			end++
		}
		raw = raw[:end]
		literal = string(raw)
		switch literal {
		case "const":
			return "CONST", literal
		case "struct":
			return "STRUCT", literal
		case "type":
			return "TYPE", literal
		case "enum":
			return "ENUM", literal
		case "default":
			return "DEFAULT", literal
		case "true", "false":
			return "BOOLEAN", literal
		case "null":
			return "NULL", literal
		default:
			return "IDENT", literal
		}
	}
	if isRootASCIIDigit(raw[0]) || (raw[0] == '-' && len(raw) > 1 && isRootASCIIDigit(raw[1])) {
		end := 1
		for end < len(raw) && raw[end] != ' ' && raw[end] != '\t' && raw[end] != '\r' && raw[end] != '\n' {
			end++
		}
		return "NUMBER", string(raw[:end])
	}
	if raw[0] == '"' {
		return "STRING", string(raw)
	}
	if strings.ContainsRune("=:!|<>,;{}[]", rune(raw[0])) {
		return string(raw[0]), string(raw[0])
	}
	return "ILLEGAL", string(raw[0])
}

func isRootASCIIIdentStart(b byte) bool {
	return (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || b == '_'
}

func isRootASCIIIdentContinue(b byte) bool {
	return isRootASCIIIdentStart(b) || isRootASCIIDigit(b)
}

func isRootASCIIDigit(b byte) bool {
	return b >= '0' && b <= '9'
}

func resolverDiagnosticMetadata(diagnostic resolverDiagnostic) (DiagnosticCode, DiagnosticPhase, error) {
	if diagnostic.code != "" {
		phase := resolverPhase(diagnostic.phase)
		if phase == "" {
			phase = phaseForDiagnosticCode(diagnostic.code)
		}
		if diagnostic.code == CodeDiagnosticTruncated {
			return diagnostic.code, phase, ErrDiagnosticLimit
		}
		return diagnostic.code, phase, nil
	}
	messageCode, messagePhase := inferDiagnosticMetadata(nil, diagnostic.message)
	code := messageCode
	phase := resolverPhase(diagnostic.phase)
	var cause error
	switch diagnostic.kind {
	case resolver.DiagDuplicateDeclaration:
		code, cause = CodeDuplicateDeclaration, ErrDuplicateDeclaration
		if strings.Contains(diagnostic.message, "struct") {
			cause = ErrDuplicateStructDefinition
		}
	case resolver.DiagNameConflict:
		code, cause = CodeStructConstConflict, ErrStructConstConflict
	case resolver.DiagUnknownName:
		code, cause = CodeUnknownReference, ErrUnknownReference
	case resolver.DiagUnknownType:
		code, cause = CodeUnknownType, ErrUnknownType
	case resolver.DiagReservedName:
		code, cause = CodeReservedName, ErrReservedName
	case resolver.DiagUnknownStruct:
		code, cause = CodeUnknownStruct, ErrUnknownStruct
	case resolver.DiagDuplicateField:
		code, cause = CodeDuplicateField, ErrDuplicateField
	case resolver.DiagUnknownField:
		code, cause = CodeInvalidObjectKey, ErrUnknownField
	case resolver.DiagMissingField:
		code, cause = CodeMissingRequiredField, ErrMissingRequiredField
	case resolver.DiagDuplicateKey:
		code, cause = CodeDuplicateKey, ErrDuplicateKey
	case resolver.DiagDuplicateBranch:
		code, cause = CodeDuplicateUnionBranch, ErrDuplicateBranch
	case resolver.DiagInvalidOptional:
		code, cause = CodeInvalidOptional, ErrInvalidOptional
	case resolver.DiagTypeArity:
		code, cause = CodeTypeArity, ErrTypeArity
	case resolver.DiagInvalidEnum:
		code = CodeEnum
	case resolver.DiagDuplicateEnumMember:
		code, cause = CodeDuplicateEnumMember, ErrDuplicateEnumMember
	case resolver.DiagInvalidDiscriminator:
		code, cause = CodeDiscriminator, ErrInvalidDiscriminator
	case resolver.DiagUnknownDiscriminator:
		code, cause = CodeDiscriminator, ErrUnknownDiscriminator
	case resolver.DiagDiscriminatorMismatch:
		code, cause = CodeDiscriminator, ErrDiscriminatorMismatch
	case resolver.DiagUnionNoMatch:
		code, cause = CodeUnionNoMatch, ErrUnionNoMatch
	case resolver.DiagAmbiguousUnion:
		code, cause = CodeUnionAmbiguous, ErrAmbiguousType
	case resolver.DiagTypeMismatch:
		code, cause = CodeTypeMismatch, ErrTypeMismatch
	case resolver.DiagNumericRange:
		code, cause = CodeNumericRange, ErrNumericRange
	case resolver.DiagEmptyInference:
		code, cause = CodeEmptyInference, ErrEmptyInference
	case resolver.DiagUnguardedRecursion:
		code, cause = CodeRecursion, ErrUnguardedRecursion
	case resolver.DiagInvalidDefault:
		code = CodeDefaultTarget
	case resolver.DiagDefaultTarget:
		code, cause = CodeDefaultTarget, ErrDefaultTarget
	case resolver.DiagDefaultNotFinal:
		code, cause = CodeDefaultTarget, ErrDefaultNotFinal
	case resolver.DiagInvalidOptionalDefault:
		code, cause = CodeInvalidOptional, ErrInvalidOptionalDefault
	case resolver.DiagInvalidNumber:
		code, phase = CodeInvalidNumber, PhaseSyntax
	case resolver.DiagLimit:
		code = CodeLimit
	case resolver.DiagValidationLimit:
		code, phase = CodeValidationLimit, PhaseValidation
	case resolver.DiagUnionLimit:
		code, phase = CodeUnionLimit, PhaseValidation
	case resolver.DiagReferenceLimit:
		code, phase, cause = CodeReferenceLimit, PhaseResolution, ErrDiagnosticLimit
	case resolver.DiagTypeDepthLimit:
		code, phase, cause = CodeLimit, PhaseResolution, ErrTypeDepth
	case resolver.DiagDiagnosticTruncated:
		code, cause = CodeDiagnosticTruncated, ErrDiagnosticLimit
	case resolver.DiagMalformed:
		code, phase = CodeSyntax, PhaseSyntax
	}
	if phase == "" {
		phase = messagePhase
	}
	return code, phase, cause
}

func phaseForDiagnosticCode(code DiagnosticCode) DiagnosticPhase {
	switch code {
	case CodeInputLimit, CodeTokenLimit, CodeDiagnosticLimit, CodeDiagnosticTruncated:
		return PhaseSyntax
	case CodeLimit, CodeReferenceLimit:
		return PhaseResolution
	case CodeValidationLimit, CodeUnionLimit:
		return PhaseValidation
	case CodeOutputLimit, CodeCycle, CodeEncoding, CodeWriter:
		return PhaseEncoding
	}
	switch {
	case strings.HasPrefix(code.String(), "TLPS1"):
		return PhaseLexical
	case strings.HasPrefix(code.String(), "TLPS2"):
		return PhaseSyntax
	case strings.HasPrefix(code.String(), "TLPS3"), strings.HasPrefix(code.String(), "TLPS4"):
		return PhaseResolution
	case strings.HasPrefix(code.String(), "TLPS5"):
		return PhaseInference
	case strings.HasPrefix(code.String(), "TLPS6"), strings.HasPrefix(code.String(), "TLPS7"):
		return PhaseValidation
	case strings.HasPrefix(code.String(), "TLPS8"), strings.HasPrefix(code.String(), "TLPS9"):
		return PhaseEncoding
	default:
		return PhaseSyntax
	}
}

func resolverPhase(phase resolver.Phase) DiagnosticPhase {
	switch phase {
	case resolver.PhaseSyntax:
		return PhaseSyntax
	case resolver.PhaseResolution:
		return PhaseResolution
	case resolver.PhaseInference:
		return PhaseInference
	case resolver.PhaseValidation:
		return PhaseValidation
	case resolver.PhaseBudget:
		return PhaseResolution
	default:
		return ""
	}
}

func rootPositionAt(source []byte, offset int) lexer.Position {
	return (&rootMaterializer{source: source}).positionAt(offset)
}

func adaptLegacyDiagnostic(source []byte, diagnostic resolverDiagnostic) resolverDiagnostic {
	lower := strings.ToLower(diagnostic.message)
	if !isStringLexicalMessage(lower) {
		return diagnostic
	}
	open := openingQuoteOffset(source, diagnostic.span.Start)
	if open < 0 && diagnostic.pos.Offset > 0 {
		open = openingQuoteOffset(source, diagnostic.pos.Offset)
	}
	if open < 0 {
		return diagnostic
	}
	if !stringIsTerminated(source, open) && strings.Contains(lower, "unescaped control") {
		diagnostic.message = "unterminated string literal"
	}
	diagnostic.span = lexer.Span{Start: open, End: open + 1}
	diagnostic.pos = lexer.Position{}
	return diagnostic
}

func isStringLexicalMessage(lower string) bool {
	return strings.Contains(lower, "unterminated string") ||
		strings.Contains(lower, "unescaped control") ||
		strings.Contains(lower, "unknown escape") ||
		strings.Contains(lower, "invalid numeric escape") ||
		strings.Contains(lower, "truncated numeric escape") ||
		strings.Contains(lower, "truncated escape") ||
		strings.Contains(lower, "unicode scalar") ||
		strings.Contains(lower, "invalid utf-8 in string")
}

func openingQuoteOffset(source []byte, offset int) int {
	if len(source) == 0 {
		return -1
	}
	index := offset
	if index >= len(source) {
		index = len(source) - 1
	}
	if index < 0 {
		return -1
	}
	for index >= 0 {
		if source[index] == '"' {
			slashes := 0
			for previous := index - 1; previous >= 0 && source[previous] == '\\'; previous-- {
				slashes++
			}
			if slashes%2 == 0 {
				return index
			}
		}
		index--
	}
	return -1
}

func stringIsTerminated(source []byte, open int) bool {
	escaped := false
	for index := open + 1; index < len(source); index++ {
		if escaped {
			escaped = false
			continue
		}
		if source[index] == '\\' {
			escaped = true
			continue
		}
		if source[index] == '"' {
			return true
		}
	}
	return false
}

func rootErrorContext(source []byte, position lexer.Position) string {
	if len(source) == 0 || position.Line < 1 || position.Column < 1 {
		return ""
	}
	lines := strings.Split(string(source), "\n")
	if position.Line > len(lines) {
		return ""
	}
	line := strings.TrimSuffix(lines[position.Line-1], "\r")
	var out bytes.Buffer
	fmt.Fprintf(&out, "  %d | %s\n", position.Line, line)
	fmt.Fprintf(&out, "      %s^", strings.Repeat(" ", position.Column-1))
	return out.String()
}
