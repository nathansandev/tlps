package spec

import (
	"bytes"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"reflect"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"

	tlps "github.com/nathansandev/tlps/go"
)

type category string

const (
	valid     category = "valid"
	invalid   category = "invalid"
	canonical category = "canonical"
	limits    category = "limits"
)

const semanticVersion = "v0.3.0"

var (
	errorPositionPattern   = regexp.MustCompile(`tlps:\s+(\d+):(\d+):`)
	identifierValuePattern = regexp.MustCompile(`expected literal value, got ident \("([^"]+)"\)`)
)

var categories = []category{valid, invalid, canonical, limits}

// testCase identifies one source fixture and its paired expectation files.
// The case identity is its category and relative filename, not a registry row.
type testCase struct {
	category category
	name     string
	source   string
	semantic string
	error    string
	output   string
	limits   string
}

type semanticRecord struct {
	kind    string
	path    string
	payload any
}

type errorExpectation struct {
	category string
	offset   int
	line     int
	column   int
}

func discover(root string) ([]testCase, error) {
	var cases []testCase
	for _, category := range categories {
		directory := filepath.Join(root, "tests", "fixtures", "spec", string(category))
		entries, err := os.ReadDir(directory)
		if err != nil {
			return nil, fmt.Errorf("read %s: %w", directory, err)
		}

		sources := make(map[string]bool)
		for _, entry := range entries {
			if !entry.IsDir() && filepath.Ext(entry.Name()) == ".tlps" {
				sources[strings.TrimSuffix(entry.Name(), ".tlps")] = true
			}
		}
		for _, entry := range entries {
			if entry.IsDir() || filepath.Ext(entry.Name()) == ".tlps" {
				continue
			}
			switch filepath.Ext(entry.Name()) {
			case ".semantic", ".error", ".output", ".limits":
			default:
				return nil, fmt.Errorf("unsupported sidecar %s", filepath.Join(string(category), entry.Name()))
			}
			stem := strings.TrimSuffix(entry.Name(), filepath.Ext(entry.Name()))
			if !sources[stem] {
				return nil, fmt.Errorf("%s has no source fixture", filepath.Join(string(category), entry.Name()))
			}
		}

		for _, entry := range entries {
			if entry.IsDir() || filepath.Ext(entry.Name()) != ".tlps" {
				continue
			}
			name := strings.TrimSuffix(entry.Name(), ".tlps")
			base := filepath.Join(directory, name)
			fixture := testCase{
				category: category,
				name:     name,
				source:   base + ".tlps",
				semantic: base + ".semantic",
				error:    base + ".error",
				output:   base + ".output",
				limits:   base + ".limits",
			}
			if err := validateSidecars(fixture); err != nil {
				return nil, err
			}
			cases = append(cases, fixture)
		}
	}

	sort.Slice(cases, func(i, j int) bool {
		if cases[i].category != cases[j].category {
			return cases[i].category < cases[j].category
		}
		return cases[i].name < cases[j].name
	})
	return cases, nil
}

func validateSidecars(fixture testCase) error {
	var required []string
	switch fixture.category {
	case valid:
		required = []string{fixture.semantic}
		if fileExists(fixture.error) || fileExists(fixture.output) || fileExists(fixture.limits) {
			return fmt.Errorf("valid fixture %s has an unexpected sidecar", fixture.name)
		}
	case invalid:
		required = []string{fixture.error}
		if fileExists(fixture.semantic) || fileExists(fixture.output) || fileExists(fixture.limits) {
			return fmt.Errorf("invalid fixture %s has an unexpected sidecar", fixture.name)
		}
	case canonical:
		required = []string{fixture.semantic, fixture.output}
		if fileExists(fixture.error) || fileExists(fixture.limits) {
			return fmt.Errorf("canonical fixture %s has an unexpected sidecar", fixture.name)
		}
	case limits:
		required = []string{fixture.limits}
		semanticExists := fileExists(fixture.semantic)
		errorExists := fileExists(fixture.error)
		if semanticExists == errorExists {
			return fmt.Errorf("%s must have exactly one semantic or error sidecar", fixture.name)
		}
		if semanticExists {
			required = append(required, fixture.semantic)
		} else {
			required = append(required, fixture.error)
		}
		if fileExists(fixture.output) {
			return fmt.Errorf("limit fixture %s has an unexpected output sidecar", fixture.name)
		}
	default:
		return fmt.Errorf("unsupported fixture category %q", fixture.category)
	}
	for _, path := range required {
		if !fileExists(path) {
			return fmt.Errorf("fixture %s is missing sidecar %s", fixture.name, filepath.Base(path))
		}
	}
	return nil
}

func fileExists(path string) bool {
	info, err := os.Stat(path)
	return err == nil && !info.IsDir()
}

func run(fixture testCase) error {
	source, err := os.ReadFile(fixture.source)
	if err != nil {
		return fmt.Errorf("read source: %w", err)
	}

	limitsConfig := tlps.DefaultLimits()
	if fixture.limits != "" && fileExists(fixture.limits) {
		limitsConfig, err = parseLimits(fixture.limits, limitsConfig)
		if err != nil {
			return err
		}
	}

	document, parseErr := tlps.ParseWithLimits(source, limitsConfig)
	expectsError := fixture.category == invalid || (fixture.category == limits && fileExists(fixture.error))
	if expectsError {
		if parseErr == nil {
			return fmt.Errorf("expected a parse or limit error")
		}
		expected, err := readErrorExpectation(fixture.error)
		if err != nil {
			return err
		}
		return compareError(source, parseErr, expected)
	}
	if parseErr != nil {
		return fmt.Errorf("unexpected parse error: %w", parseErr)
	}
	if err := compareSemantic(fixture.semantic, document); err != nil {
		return err
	}
	if fixture.category != canonical {
		return nil
	}

	expected, err := os.ReadFile(fixture.output)
	if err != nil {
		return fmt.Errorf("read canonical output: %w", err)
	}
	actual, err := document.Marshal()
	if err != nil {
		return fmt.Errorf("marshal canonical output: %w", err)
	}
	if !bytes.Equal(actual, expected) {
		return fmt.Errorf("canonical output differs from %s", filepath.Base(fixture.output))
	}
	reparsed, err := tlps.Parse(actual)
	if err != nil {
		return fmt.Errorf("canonical output is not parseable: %w", err)
	}
	if !document.Equal(reparsed) {
		return fmt.Errorf("canonical output is not semantically idempotent")
	}
	return nil
}

func compareSemantic(path string, document *tlps.Document) error {
	expected, err := readSemanticSidecar(path)
	if err != nil {
		return err
	}
	actual, err := semanticRecords(document)
	if err != nil {
		return fmt.Errorf("build semantic records: %w", err)
	}
	if len(actual) != len(expected) {
		return fmt.Errorf("semantic sidecar %s has %d records, implementation produced %d", filepath.Base(path), len(expected), len(actual))
	}
	for i := range expected {
		if expected[i].kind != actual[i].kind || expected[i].path != actual[i].path {
			return fmt.Errorf("semantic record %d differs: expected %s %s, got %s %s", i+1, expected[i].kind, expected[i].path, actual[i].kind, actual[i].path)
		}
		expectedPayload, err := normalizeJSON(expected[i].payload)
		if err != nil {
			return fmt.Errorf("normalize expected semantic record %d: %w", i+1, err)
		}
		actualPayload, err := normalizeJSON(actual[i].payload)
		if err != nil {
			return fmt.Errorf("normalize actual semantic record %d: %w", i+1, err)
		}
		if !reflect.DeepEqual(expectedPayload, actualPayload) {
			return fmt.Errorf("semantic record %d differs at %s", i+1, expected[i].path)
		}
	}
	return nil
}

func readSemanticSidecar(path string) ([]semanticRecord, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		return nil, fmt.Errorf("read semantic sidecar: %w", err)
	}
	var records []semanticRecord
	for lineNumber, line := range strings.Split(string(data), "\n") {
		if strings.TrimSpace(line) == "" {
			continue
		}
		parts := strings.SplitN(line, "\t", 3)
		if len(parts) != 3 || strings.TrimSpace(parts[0]) == "" || (strings.TrimSpace(parts[1]) == "" && strings.TrimSpace(parts[0]) != "document") {
			return nil, fmt.Errorf("invalid semantic sidecar %s line %d", filepath.Base(path), lineNumber+1)
		}
		var payload any
		if err := json.Unmarshal([]byte(parts[2]), &payload); err != nil {
			return nil, fmt.Errorf("invalid semantic sidecar %s line %d: %w", filepath.Base(path), lineNumber+1, err)
		}
		records = append(records, semanticRecord{kind: strings.TrimSpace(parts[0]), path: strings.TrimSpace(parts[1]), payload: payload})
	}
	return records, nil
}

func normalizeJSON(value any) (any, error) {
	data, err := json.Marshal(value)
	if err != nil {
		return nil, err
	}
	var normalized any
	decoder := json.NewDecoder(bytes.NewReader(data))
	decoder.UseNumber()
	if err := decoder.Decode(&normalized); err != nil {
		return nil, err
	}
	return normalized, nil
}

func semanticRecords(document *tlps.Document) ([]semanticRecord, error) {
	names := nonNilStrings(document.Names())
	defaultName, hasDefault := document.DefaultName()
	var defaultValue any
	if hasDefault {
		defaultValue = defaultName
	}
	records := []semanticRecord{{
		kind: "document",
		path: "",
		payload: map[string]any{
			"version":   semanticVersion,
			"root_kind": "object",
			"constants": names,
			"default":   defaultValue,
		},
	}}

	declarations := document.Declarations()
	for _, declaration := range declarations {
		if err := appendSchemaRecords(&records, declaration); err != nil {
			return nil, err
		}
	}
	for _, declaration := range declarations {
		payload := map[string]any{
			"index":        declaration.Index(),
			"kind":         string(declaration.Kind()),
			"name":         declaration.Name(),
			"dependencies": nonNilStrings(declaration.Dependencies()),
		}
		switch declaration.Kind() {
		case tlps.DeclarationConst:
			payload["declared_type"] = semanticType(declaration.DeclaredType())
			payload["inferred_type"] = semanticType(declaration.InferredType())
			payload["value_path"] = "/values/" + pathSegment(declaration.Name())
			if value := declaration.Value(); value != nil && value.Reference() != "" {
				payload["reference"] = value.Reference()
			}
		case tlps.DeclarationType, tlps.DeclarationStruct, tlps.DeclarationEnum:
			payload["declared_type"] = semanticType(declaration.DeclaredType())
			payload["inferred_type"] = semanticType(declaration.InferredType())
		}
		records = append(records, semanticRecord{
			kind:    "declaration",
			path:    fmt.Sprintf("/declarations/%d", declaration.Index()),
			payload: payload,
		})
		if declaration.Kind() == tlps.DeclarationConst {
			value := declaration.Value()
			if value == nil {
				return nil, fmt.Errorf("constant %q has no value", declaration.Name())
			}
			if err := appendValueRecords(&records, value, "/values/"+pathSegment(declaration.Name()), true); err != nil {
				return nil, err
			}
		}
	}
	return records, nil
}

func appendSchemaRecords(records *[]semanticRecord, declaration *tlps.Declaration) error {
	switch declaration.Kind() {
	case tlps.DeclarationType:
		typ := declaration.InferredType()
		if typ == nil {
			return fmt.Errorf("type declaration %q has no inferred type", declaration.Name())
		}
		payload := map[string]any{
			"kind":       "alias",
			"name":       declaration.Name(),
			"underlying": semanticType(declaration.DeclaredType()),
			"identity":   typ.Identity(),
		}
		if typ.Kind() == tlps.TypeUnion {
			branches := make([]string, 0, len(typ.Branches()))
			for _, branch := range typ.Branches() {
				branches = append(branches, branch.String())
			}
			payload = map[string]any{
				"kind":     "union",
				"name":     declaration.Name(),
				"branches": branches,
				"identity": typ.Identity(),
			}
		}
		*records = append(*records, semanticRecord{kind: "schema", path: "/types/" + pathSegment(declaration.Name()), payload: payload})
	case tlps.DeclarationStruct:
		structure := declaration.Struct()
		if structure == nil {
			return fmt.Errorf("struct declaration %q has no schema", declaration.Name())
		}
		fields := structure.Fields()
		fieldNames := make([]string, 0, len(fields))
		for _, field := range fields {
			fieldNames = append(fieldNames, field.Name())
		}
		*records = append(*records, semanticRecord{
			kind: "schema",
			path: "/types/" + pathSegment(declaration.Name()),
			payload: map[string]any{
				"kind":     "struct",
				"name":     declaration.Name(),
				"identity": declaration.InferredType().Identity(),
				"fields":   nonNilStrings(fieldNames),
			},
		})
		for _, field := range fields {
			payload := map[string]any{
				"name":        field.Name(),
				"type":        field.Type().String(),
				"required":    field.Required(),
				"optional":    field.Optional(),
				"has_default": field.HasDefault(),
			}
			if field.HasDefault() {
				defaultPayload, err := valueSummaryPayload(field.Default())
				if err != nil {
					return err
				}
				payload["default"] = defaultPayload
			}
			*records = append(*records, semanticRecord{
				kind:    "field",
				path:    "/types/" + pathSegment(declaration.Name()) + "/fields/" + pathSegment(field.Name()),
				payload: payload,
			})
		}
	case tlps.DeclarationEnum:
		enum := declaration.Enum()
		if enum == nil {
			return fmt.Errorf("enum declaration %q has no schema", declaration.Name())
		}
		members := enum.Members()
		memberNames := make([]string, 0, len(members))
		for _, member := range members {
			memberNames = append(memberNames, member.Name())
		}
		*records = append(*records, semanticRecord{
			kind: "schema",
			path: "/types/" + pathSegment(declaration.Name()),
			payload: map[string]any{
				"kind":     "enum",
				"name":     declaration.Name(),
				"backing":  enum.BackingType().String(),
				"identity": declaration.InferredType().Identity(),
				"members":  nonNilStrings(memberNames),
			},
		})
		for i, member := range members {
			valuePayload, err := valueSummaryPayload(member.Value())
			if err != nil {
				return err
			}
			*records = append(*records, semanticRecord{
				kind:    "enum-member",
				path:    fmt.Sprintf("/types/%s/members/%d", pathSegment(declaration.Name()), i),
				payload: map[string]any{"name": member.Name(), "value": valuePayload},
			})
		}
	}
	return nil
}

func appendValueRecords(records *[]semanticRecord, value *tlps.Value, path string, root bool) error {
	payload, err := valuePayload(value, root || nestedDeclaredTypeIsObservable(value.DeclaredType()))
	if err != nil {
		return err
	}
	*records = append(*records, semanticRecord{kind: "value", path: path, payload: payload})
	if value.Reference() != "" && (!root || value.StructName() != "") {
		return nil
	}
	switch value.Category() {
	case tlps.CategoryArray:
		for i, child := range value.Children() {
			if err := appendValueRecords(records, child, fmt.Sprintf("%s/%d", path, i), false); err != nil {
				return err
			}
		}
	case tlps.CategoryObject:
		for _, key := range value.Keys() {
			child := value.Child(key)
			if child == nil {
				return fmt.Errorf("object value at %s has nil child %q", path, key)
			}
			if err := appendValueRecords(records, child, path+"/"+pathSegment(key), false); err != nil {
				return err
			}
		}
	}
	return nil
}

func valuePayload(value *tlps.Value, includeDeclared bool) (map[string]any, error) {
	if value == nil {
		return nil, fmt.Errorf("nil value in semantic record")
	}
	payload := map[string]any{
		"category": string(value.Category()),
		"type":     semanticType(value.Type()),
	}
	if includeDeclared {
		if declared := value.DeclaredType(); declared != nil {
			payload["declared_type"] = declared.String()
		}
	}
	switch value.Category() {
	case tlps.CategoryString:
		text, ok := value.StringValue()
		if !ok {
			return nil, fmt.Errorf("string value has no string payload")
		}
		payload["value"] = text
	case tlps.CategoryNumber:
		number, ok := value.NumberValue()
		if !ok {
			return nil, fmt.Errorf("number value has no number payload")
		}
		canonical, err := number.Canonical()
		if err != nil {
			return nil, fmt.Errorf("canonicalize number %q: %w", number, err)
		}
		payload["lexeme"] = number.String()
		payload["canonical"] = canonical
	case tlps.CategoryBool:
		boolean, ok := value.BoolValue()
		if !ok {
			return nil, fmt.Errorf("bool value has no bool payload")
		}
		payload["value"] = boolean
	case tlps.CategoryArray:
		payload["length"] = len(value.Children())
		if typ := value.Type(); typ != nil && typ.Kind() == tlps.TypeArray {
			payload["mixed"] = typ.IsMixed()
		}
	case tlps.CategoryObject:
		payload["keys"] = nonNilStrings(value.Keys())
		if typ := value.Type(); typ != nil && typ.Kind() == tlps.TypeMap {
			payload["mixed"] = typ.IsMixed()
		}
	}
	addValueMetadata(payload, value)
	return payload, nil
}

func nestedDeclaredTypeIsObservable(typ *tlps.Type) bool {
	if typ == nil {
		return false
	}
	switch typ.Kind() {
	case tlps.TypeAlias, tlps.TypeEnum, tlps.TypeUnion,
		tlps.TypeNull, tlps.TypeInt8, tlps.TypeInt16, tlps.TypeInt32, tlps.TypeInt64,
		tlps.TypeUint8, tlps.TypeUint16, tlps.TypeUint32, tlps.TypeUint64,
		tlps.TypeFloat32, tlps.TypeFloat64, tlps.TypeArray, tlps.TypeMap,
		tlps.TypeTuple, tlps.TypeOptional:
		return true
	default:
		return false
	}
}

func valueSummaryPayload(value *tlps.Value) (map[string]any, error) {
	if value == nil {
		return nil, fmt.Errorf("nil default or enum value in semantic record")
	}
	payload := map[string]any{"category": string(value.Category())}
	switch value.Category() {
	case tlps.CategoryNull:
		payload["type"] = semanticType(value.Type())
	case tlps.CategoryString:
		text, ok := value.StringValue()
		if !ok {
			return nil, fmt.Errorf("string summary has no string payload")
		}
		payload["value"] = text
	case tlps.CategoryNumber:
		number, ok := value.NumberValue()
		if !ok {
			return nil, fmt.Errorf("number summary has no number payload")
		}
		canonical, err := number.Canonical()
		if err != nil {
			return nil, fmt.Errorf("canonicalize number %q: %w", number, err)
		}
		payload["lexeme"] = number.String()
		payload["canonical"] = canonical
	case tlps.CategoryBool:
		boolean, ok := value.BoolValue()
		if !ok {
			return nil, fmt.Errorf("bool summary has no bool payload")
		}
		payload["value"] = boolean
	case tlps.CategoryArray:
		payload["type"] = semanticType(value.Type())
		payload["length"] = len(value.Children())
		if typ := value.Type(); typ != nil && typ.Kind() == tlps.TypeArray {
			payload["mixed"] = typ.IsMixed()
		}
	case tlps.CategoryObject:
		payload["type"] = semanticType(value.Type())
		payload["keys"] = nonNilStrings(value.Keys())
		if typ := value.Type(); typ != nil && typ.Kind() == tlps.TypeMap {
			payload["mixed"] = typ.IsMixed()
		}
	}
	addValueMetadata(payload, value)
	return payload, nil
}

func addValueMetadata(payload map[string]any, value *tlps.Value) {
	if enum := value.EnumName(); enum != "" {
		payload["enum"] = enum
	}
	if member := value.EnumMember(); member != "" {
		payload["member"] = member
	}
	if structure := value.StructName(); structure != "" {
		payload["struct"] = structure
		if value.Reference() == "" {
			payload["forced"] = value.IsForced()
			payload["absent_fields"] = nonNilStrings(value.AbsentFields())
		}
	}
	if dynamic := value.DynamicType(); dynamic != nil && value.UnionBranch() != "" {
		payload["dynamic_type"] = dynamic.String()
		payload["union_branch"] = value.UnionBranch()
	}
	if reference := value.Reference(); reference != "" {
		payload["reference"] = reference
	}
	if value.Provenance() == "const reference" {
		payload["provenance"] = value.Provenance()
	}
	if value.IsExtra() {
		payload["extra"] = true
	}
	if discriminator := value.UnionDiscriminator(); discriminator != "" {
		payload["discriminator"] = discriminator
	}
}

func semanticType(typ *tlps.Type) any {
	if typ == nil {
		return nil
	}
	return typ.String()
}

func nonNilStrings(values []string) []string {
	if values == nil {
		return []string{}
	}
	return values
}

func pathSegment(value string) string {
	value = strings.ReplaceAll(value, "~", "~0")
	return strings.ReplaceAll(value, "/", "~1")
}

func compareError(source []byte, actual error, expected errorExpectation) error {
	category := classifyError(actual)
	if category == "invalid-value" && isForwardReference(source, actual) {
		category = "forward-reference"
	}
	if category != expected.category {
		return fmt.Errorf("error category differs: expected %q, got %q (%v)", expected.category, category, actual)
	}
	line, column, ok := errorPosition(actual)
	if !ok {
		// The input-byte limit is charged before lexing and intentionally has no
		// source context in its public error string. Its canonical position is
		// the beginning of the input.
		if expected.category == "resource-limit" && strings.Contains(actual.Error(), "input exceeds configured limit") {
			line, column = 1, 1
		} else {
			return fmt.Errorf("error has no positional diagnostic: %v", actual)
		}
	}
	offset := sourceOffset(source, line, column)
	if line != expected.line || column != expected.column || offset != expected.offset {
		return fmt.Errorf("error position differs: expected offset=%d line=%d column=%d, got offset=%d line=%d column=%d", expected.offset, expected.line, expected.column, offset, line, column)
	}
	return nil
}

func isForwardReference(source []byte, err error) bool {
	message := strings.ToLower(err.Error())
	match := identifierValuePattern.FindStringSubmatch(message)
	if len(match) != 2 {
		return false
	}
	line, column, ok := errorPosition(err)
	if !ok {
		return false
	}
	byteOffset := sourceByteOffset(source, line, column)
	if byteOffset < 0 || byteOffset >= len(source) {
		return false
	}
	declaration := []byte("const " + match[1])
	return bytes.Contains(source[byteOffset:], declaration)
}

func errorPosition(err error) (line, column int, ok bool) {
	match := errorPositionPattern.FindStringSubmatch(err.Error())
	if len(match) != 3 {
		return 0, 0, false
	}
	line, lineErr := strconv.Atoi(match[1])
	column, columnErr := strconv.Atoi(match[2])
	return line, column, lineErr == nil && columnErr == nil && line > 0 && column > 0
}

func sourceOffset(source []byte, line, column int) int {
	byteOffset := sourceByteOffset(source, line, column)
	if byteOffset < 0 {
		return -1
	}
	return utf8.RuneCount(source[:byteOffset])
}

func sourceByteOffset(source []byte, line, column int) int {
	if line < 1 || column < 1 {
		return -1
	}
	currentLine := 1
	lineStart := 0
	for index := 0; currentLine < line && index < len(source); {
		runeValue, runeSize := utf8.DecodeRune(source[index:])
		if runeSize == 0 {
			runeSize = 1
		}
		if runeValue == '\n' {
			currentLine++
			lineStart = index + runeSize
		}
		index += runeSize
	}
	if currentLine != line {
		return -1
	}
	lineText := source[lineStart:]
	if nextLine := bytes.IndexByte(lineText, '\n'); nextLine >= 0 {
		lineText = lineText[:nextLine]
	}
	if column-1 > utf8.RuneCount(lineText) {
		return -1
	}
	byteOffset := lineStart
	for remaining := column - 1; remaining > 0; remaining-- {
		_, size := utf8.DecodeRune(source[byteOffset:])
		if size == 0 {
			size = 1
		}
		byteOffset += size
	}
	return byteOffset
}

func classifyError(err error) string {
	message := strings.ToLower(err.Error())
	if strings.Contains(message, "value is not an explicit member of enum") {
		return "enum-value-mismatch"
	}
	sentinels := []struct {
		sentinel error
		category string
	}{
		{tlps.ErrDuplicateStructDefinition, "duplicate-struct"},
		{tlps.ErrDuplicateField, "duplicate-field"},
		{tlps.ErrUnknownField, "unknown-field"},
		{tlps.ErrUnknownStruct, "unknown-struct"},
		{tlps.ErrStructConstConflict, "struct-const-conflict"},
		{tlps.ErrDuplicateKey, "duplicate-key"},
		{tlps.ErrDuplicateDeclaration, "duplicate-declaration"},
		{tlps.ErrDuplicateEnumMember, "duplicate-enum-member"},
		{tlps.ErrUnknownType, "unknown-type"},
		{tlps.ErrTypeArity, "type-arity"},
		{tlps.ErrTypeDepth, "resource-limit"},
		{tlps.ErrTypeMismatch, "type-mismatch"},
		{tlps.ErrNumericRange, "numeric-range"},
		{tlps.ErrEmptyInference, "empty-inference"},
		{tlps.ErrInvalidOptional, "invalid-optional"},
		{tlps.ErrInvalidOptionalDefault, "invalid-optional-default"},
		{tlps.ErrAmbiguousType, "ambiguous-type"},
		{tlps.ErrMissingRequiredField, "missing-required-field"},
		{tlps.ErrUnguardedRecursion, "unguarded-recursion"},
		{tlps.ErrDuplicateBranch, "duplicate-union-branch"},
		{tlps.ErrUnionNoMatch, "type-mismatch"},
		{tlps.ErrInvalidDiscriminator, "invalid-discriminator"},
		{tlps.ErrUnknownDiscriminator, "invalid-discriminator"},
		{tlps.ErrDiscriminatorMismatch, "type-mismatch"},
	}
	for _, entry := range sentinels {
		if errors.Is(err, entry.sentinel) {
			return entry.category
		}
	}
	switch {
	case strings.Contains(message, "input exceeds configured limit"),
		strings.Contains(message, "limit exceeded"),
		strings.Contains(message, "exceeds configured limit"),
		strings.Contains(message, "maximum type expression depth exceeded"),
		strings.Contains(message, "value node limit exceeded"),
		strings.Contains(message, "maximum value depth exceeded"):
		return "resource-limit"
	case strings.Contains(message, "byte order mark"):
		return "bom"
	case strings.Contains(message, "invalid utf-8"):
		return "invalid-utf8"
	case strings.Contains(message, "nul character"):
		return "nul"
	case strings.Contains(message, "non-ascii identifier"):
		return "non-ascii-identifier"
	case strings.Contains(message, "unterminated string"):
		return "unterminated-string"
	case strings.Contains(message, "unterminated block comment"):
		return "unterminated-comment"
	case strings.Contains(message, "unescaped control character"):
		return "unescaped-control"
	case strings.Contains(message, "numeric escape is not a unicode scalar"):
		return "non-scalar-escape"
	case strings.Contains(message, "invalid numeric escape"):
		return "invalid-numeric-escape"
	case strings.Contains(message, "truncated numeric escape"):
		return "truncated-numeric-escape"
	case strings.Contains(message, "truncated escape"):
		return "truncated-escape"
	case strings.Contains(message, "unknown escape"):
		return "unknown-escape"
	case strings.Contains(message, "invalid number literal"):
		return "invalid-number"
	case strings.Contains(message, "got illegal (\".\")"),
		strings.Contains(message, "got illegal (\"+\")"):
		return "invalid-number"
	case strings.Contains(message, "enum members require semicolon"):
		return "enum-separator"
	case strings.Contains(message, "default declaration must be the final"):
		return "default-not-final"
	case strings.Contains(message, "default target"):
		return "default-target"
	case strings.Contains(message, "conflicts with builtin"):
		return "reserved-name"
	case strings.Contains(message, "expected map key, got") && containsReservedToken(message):
		return "reserved-object-key"
	case strings.Contains(message, "expected ,, got"):
		return "missing-comma"
	case strings.Contains(message, "expected literal value"):
		return "invalid-value"
	case strings.Contains(message, "expected "):
		return "invalid-declaration"
	}
	return ""
}

func containsReservedToken(message string) bool {
	for _, token := range []string{"const", "struct", "type", "enum", "default", "true", "false", "null"} {
		if strings.Contains(message, "got "+token) {
			return true
		}
	}
	return false
}

func readErrorExpectation(path string) (errorExpectation, error) {
	var expected errorExpectation
	data, err := os.ReadFile(path)
	if err != nil {
		return expected, fmt.Errorf("read error sidecar: %w", err)
	}
	fields := make(map[string]string)
	for lineNumber, line := range strings.Split(string(data), "\n") {
		if strings.TrimSpace(line) == "" {
			continue
		}
		parts := strings.SplitN(line, "=", 2)
		if len(parts) != 2 || strings.TrimSpace(parts[0]) == "" {
			return expected, fmt.Errorf("invalid error sidecar %s line %d", filepath.Base(path), lineNumber+1)
		}
		key := strings.TrimSpace(parts[0])
		if _, exists := fields[key]; exists {
			return expected, fmt.Errorf("error sidecar %s repeats %s", filepath.Base(path), key)
		}
		fields[key] = strings.TrimSpace(parts[1])
	}
	if fields["category"] == "" {
		return expected, fmt.Errorf("error sidecar %s is missing category", filepath.Base(path))
	}
	expected.category = fields["category"]
	for _, key := range []string{"offset", "line", "column"} {
		if fields[key] == "" {
			return expected, fmt.Errorf("error sidecar %s is missing %s", filepath.Base(path), key)
		}
		value, err := strconv.Atoi(fields[key])
		if err != nil {
			return expected, fmt.Errorf("error sidecar %s has invalid %s: %w", filepath.Base(path), key, err)
		}
		switch key {
		case "offset":
			expected.offset = value
		case "line":
			expected.line = value
		case "column":
			expected.column = value
		}
	}
	if expected.offset < 0 || expected.line < 1 || expected.column < 1 {
		return expected, fmt.Errorf("error sidecar %s has a non-positive position", filepath.Base(path))
	}
	return expected, nil
}

func parseLimits(path string, limits tlps.Limits) (tlps.Limits, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		return limits, fmt.Errorf("read limits sidecar: %w", err)
	}
	seen := make(map[string]struct{})
	for lineNumber, line := range strings.Split(string(data), "\n") {
		line = strings.TrimSpace(line)
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		parts := strings.SplitN(line, "=", 2)
		if len(parts) != 2 {
			return limits, fmt.Errorf("invalid limits sidecar %s line %d", filepath.Base(path), lineNumber+1)
		}
		key := strings.TrimSpace(parts[0])
		if key == "" {
			return limits, fmt.Errorf("invalid limits sidecar %s line %d", filepath.Base(path), lineNumber+1)
		}
		if _, exists := seen[key]; exists {
			return limits, fmt.Errorf("limits sidecar %s repeats %s", filepath.Base(path), key)
		}
		seen[key] = struct{}{}
		value, err := strconv.Atoi(strings.TrimSpace(parts[1]))
		if err != nil || value < 0 {
			return limits, fmt.Errorf("invalid limits sidecar %s line %d", filepath.Base(path), lineNumber+1)
		}
		switch key {
		case "max_input_bytes":
			limits.MaxInputBytes = int64(value)
		case "max_depth":
			limits.MaxDepth = value
		case "max_type_depth":
			limits.MaxTypeDepth = value
		case "max_type_nodes":
			limits.MaxTypeNodes = value
		case "max_declarations":
			limits.MaxDeclarations = value
		case "max_identifier_bytes":
			limits.MaxIdentifierBytes = value
		case "max_struct_fields":
			limits.MaxStructFields = value
		case "max_map_entries":
			limits.MaxMapEntries = value
		case "max_array_entries":
			limits.MaxArrayEntries = value
		case "max_string_bytes":
			limits.MaxStringBytes = value
		case "max_value_nodes":
			limits.MaxValueNodes = value
		case "max_enum_members":
			limits.MaxEnumMembers = value
		case "max_union_branches":
			limits.MaxUnionBranches = value
		default:
			return limits, fmt.Errorf("unknown limit %q in %s", key, filepath.Base(path))
		}
	}
	return limits, nil
}
