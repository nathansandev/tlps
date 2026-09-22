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
	"github.com/nathansandev/tlps/go/lexer"
)

type category string

const (
	valid     category = "valid"
	invalid   category = "invalid"
	canonical category = "canonical"
	limits    category = "limits"
)

const (
	semanticVersion       = "v0.3.0"
	discriminatorVersion  = "v0.4.0"
	expectedValuesSuffix  = ".expected.values"
	expectedOutputSuffix  = ".expected.output"
	expectedErrorSuffix   = ".expected.error"
	limitsCompanionSuffix = ".limits"
)

var (
	errorPositionPattern   = regexp.MustCompile(`tlps:\s+(\d+):(\d+):`)
	identifierValuePattern = regexp.MustCompile(`expected literal value, got ident \("([^"]+)"\)`)
)

var categories = []category{valid, invalid, canonical, limits}

// testCase identifies one source fixture and its paired expectation files.
// Cases are discovered from the category directory layout; no manifest is required.
type testCase struct {
	category       category
	name           string
	source         string
	expectedValues string
	expectedError  string
	expectedOutput string
	limits         string
}

type semanticRecord struct {
	kind string
	path string
	data any
}

type errorExpectation struct {
	category string
	code     string
	severity string
	phase    string
	origin   string
	offset   int
	endOffset int
	line     int
	column   int
	endLine  int
	endColumn int
	path     string
	cause    string
	related  string
	fields   map[string]bool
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
			if entry.IsDir() {
				return nil, fmt.Errorf("unsupported fixture entry %s", filepath.Join(string(category), entry.Name()))
			}
			if filepath.Ext(entry.Name()) == ".tlps" {
				if err := requireRegularFixtureFile(filepath.Join(directory, entry.Name())); err != nil {
					return nil, err
				}
				sources[strings.TrimSuffix(entry.Name(), ".tlps")] = true
			}
		}
		for _, entry := range entries {
			if filepath.Ext(entry.Name()) == ".tlps" {
				continue
			}
			stem, ok := companionStem(entry.Name())
			if !ok {
				return nil, fmt.Errorf("unsupported companion file %s", filepath.Join(string(category), entry.Name()))
			}
			if !sources[stem] {
				return nil, fmt.Errorf("%s has no source fixture", filepath.Join(string(category), entry.Name()))
			}
			if err := requireRegularFixtureFile(filepath.Join(directory, entry.Name())); err != nil {
				return nil, err
			}
		}

		for _, entry := range entries {
			if entry.IsDir() || filepath.Ext(entry.Name()) != ".tlps" {
				continue
			}
			name := strings.TrimSuffix(entry.Name(), ".tlps")
			base := filepath.Join(directory, name)
			fixture := testCase{
				category:       category,
				name:           name,
				source:         base + ".tlps",
				expectedValues: base + expectedValuesSuffix,
				expectedError:  base + expectedErrorSuffix,
				expectedOutput: base + expectedOutputSuffix,
				limits:         base + limitsCompanionSuffix,
			}
			if err := validateCompanionFiles(fixture); err != nil {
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

func companionStem(name string) (string, bool) {
	for _, suffix := range []string{
		expectedValuesSuffix,
		expectedErrorSuffix,
		expectedOutputSuffix,
		limitsCompanionSuffix,
	} {
		if strings.HasSuffix(name, suffix) {
			return strings.TrimSuffix(name, suffix), true
		}
	}
	return "", false
}

func validateCompanionFiles(fixture testCase) error {
	present := make(map[string]bool)
	for _, path := range []string{fixture.expectedValues, fixture.expectedError, fixture.expectedOutput, fixture.limits} {
		if path == "" {
			continue
		}
		exists, err := companionFilePresent(path)
		if err != nil {
			return err
		}
		present[path] = exists
	}
	has := func(path string) bool { return present[path] }

	var required []string
	switch fixture.category {
	case valid:
		required = []string{fixture.expectedValues}
		if has(fixture.expectedError) || has(fixture.expectedOutput) || has(fixture.limits) {
			return fmt.Errorf("valid fixture %s has an unexpected companion file", fixture.name)
		}
	case invalid:
		required = []string{fixture.expectedError}
		if has(fixture.expectedValues) || has(fixture.expectedOutput) || has(fixture.limits) {
			return fmt.Errorf("invalid fixture %s has an unexpected companion file", fixture.name)
		}
	case canonical:
		required = []string{fixture.expectedValues, fixture.expectedOutput}
		if has(fixture.expectedError) || has(fixture.limits) {
			return fmt.Errorf("canonical fixture %s has an unexpected companion file", fixture.name)
		}
	case limits:
		required = []string{fixture.limits}
		expectedValuesExists := has(fixture.expectedValues)
		expectedErrorExists := has(fixture.expectedError)
		if expectedValuesExists == expectedErrorExists {
			return fmt.Errorf("%s must have exactly one semantic or error companion file", fixture.name)
		}
		if expectedValuesExists {
			required = append(required, fixture.expectedValues)
		} else {
			required = append(required, fixture.expectedError)
		}
		if fileExists(fixture.expectedOutput) {
			return fmt.Errorf("limit fixture %s has an unexpected output companion file", fixture.name)
		}
	default:
		return fmt.Errorf("unsupported fixture category %q", fixture.category)
	}
	for _, path := range required {
		if !fileExists(path) {
			return fmt.Errorf("fixture %s is missing companion file %s", fixture.name, filepath.Base(path))
		}
	}
	return nil
}

func fileExists(path string) bool {
	exists, err := companionFilePresent(path)
	return err == nil && exists
}

func requireRegularFixtureFile(path string) error {
	info, err := os.Stat(path)
	if err != nil {
		return fmt.Errorf("inspect fixture file %s: %w", path, err)
	}
	if !info.Mode().IsRegular() {
		return fmt.Errorf("fixture path %s is not a regular file", path)
	}
	return nil
}

func companionFilePresent(path string) (bool, error) {
	info, err := os.Stat(path)
	if err != nil {
		if os.IsNotExist(err) {
			return false, nil
		}
		return false, fmt.Errorf("inspect companion file %s: %w", path, err)
	}
	if !info.Mode().IsRegular() {
		return true, fmt.Errorf("companion path %s is not a regular file", path)
	}
	return true, nil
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
	expectsError := fixture.category == invalid || (fixture.category == limits && fileExists(fixture.expectedError))
	if expectsError {
		if parseErr == nil {
			return fmt.Errorf("expected a parse or limit error")
		}
		expected, err := readExpectedError(fixture.expectedError)
		if err != nil {
			return err
		}
		return compareError(source, parseErr, expected)
	}
	if parseErr != nil {
		return fmt.Errorf("unexpected parse error: %w", parseErr)
	}
	if err := compareExpectedValues(fixture.expectedValues, document); err != nil {
		return err
	}
	if fixture.category != canonical {
		return nil
	}

	expected, err := os.ReadFile(fixture.expectedOutput)
	if err != nil {
		return fmt.Errorf("read canonical output: %w", err)
	}
	actual, err := document.Marshal()
	if err != nil {
		return fmt.Errorf("marshal canonical output: %w", err)
	}
	if !bytes.Equal(actual, expected) {
		return fmt.Errorf("canonical output differs from %s", filepath.Base(fixture.expectedOutput))
	}
	reparsed, err := tlps.Parse(actual)
	if err != nil {
		return fmt.Errorf("canonical output is not parseable: %w", err)
	}
	if !document.Equal(reparsed) {
		return fmt.Errorf("canonical output is not semantically idempotent")
	}
	if err := compareDocumentSemantics(document, reparsed); err != nil {
		return fmt.Errorf("canonical output changed typed or origin metadata: %w", err)
	}
	second, err := reparsed.Marshal()
	if err != nil {
		return fmt.Errorf("marshal reparsed canonical output: %w", err)
	}
	if !bytes.Equal(second, expected) {
		return fmt.Errorf("reparsed canonical output differs from %s", filepath.Base(fixture.expectedOutput))
	}
	return nil
}

func compareExpectedValues(path string, document *tlps.Document) error {
	expected, err := readExpectedValues(path)
	if err != nil {
		return err
	}
	actual, err := semanticRecords(document)
	if err != nil {
		return fmt.Errorf("build semantic records: %w", err)
	}
	return compareSemanticRecords(expected, actual, filepath.Base(path))
}

func compareDocumentSemantics(left, right *tlps.Document) error {
	leftRecords, err := semanticRecords(left)
	if err != nil {
		return fmt.Errorf("build original semantic records: %w", err)
	}
	rightRecords, err := semanticRecords(right)
	if err != nil {
		return fmt.Errorf("build reparsed semantic records: %w", err)
	}
	leftRecords = canonicalComparisonRecords(leftRecords)
	rightRecords = canonicalComparisonRecords(rightRecords)
	return compareSemanticRecords(leftRecords, rightRecords, "canonical reparse")
}

func canonicalComparisonRecords(records []semanticRecord) []semanticRecord {
	result := append([]semanticRecord(nil), records...)
	for i, record := range result {
		data, ok := record.data.(map[string]any)
		if !ok {
			continue
		}
		copy := make(map[string]any, len(data))
		for key, value := range data {
			copy[key] = value
		}
		delete(copy, "discriminator_position")
		delete(copy, "lexeme")
		result[i].data = copy
	}
	return result
}

func compareSemanticRecords(expected, actual []semanticRecord, label string) error {
	if len(actual) != len(expected) {
		return fmt.Errorf("%s has %d records, implementation produced %d", label, len(expected), len(actual))
	}
	for i := range expected {
		if expected[i].kind != actual[i].kind || expected[i].path != actual[i].path {
			return fmt.Errorf("semantic record %d differs in %s: expected %s %s, got %s %s", i+1, label, expected[i].kind, expected[i].path, actual[i].kind, actual[i].path)
		}
		expectedData, err := normalizeJSON(expected[i].data)
		if err != nil {
			return fmt.Errorf("normalize expected semantic record %d in %s: %w", i+1, label, err)
		}
		actualData, err := normalizeJSON(actual[i].data)
		if err != nil {
			return fmt.Errorf("normalize actual semantic record %d in %s: %w", i+1, label, err)
		}
		if !reflect.DeepEqual(expectedData, actualData) {
			return fmt.Errorf("semantic record %d differs at %s in %s", i+1, expected[i].path, label)
		}
	}
	return nil
}

func readExpectedValues(path string) ([]semanticRecord, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		return nil, fmt.Errorf("read semantic companion file: %w", err)
	}
	var records []semanticRecord
	for lineNumber, line := range strings.Split(string(data), "\n") {
		if strings.TrimSpace(line) == "" {
			continue
		}
		parts := strings.SplitN(line, "\t", 3)
		if len(parts) != 3 || strings.TrimSpace(parts[0]) == "" || (strings.TrimSpace(parts[1]) == "" && strings.TrimSpace(parts[0]) != "document") {
			return nil, fmt.Errorf("invalid semantic companion file %s line %d", filepath.Base(path), lineNumber+1)
		}
		var data any
		if err := json.Unmarshal([]byte(parts[2]), &data); err != nil {
			return nil, fmt.Errorf("invalid semantic companion file %s line %d: %w", filepath.Base(path), lineNumber+1, err)
		}
		records = append(records, semanticRecord{kind: strings.TrimSpace(parts[0]), path: strings.TrimSpace(parts[1]), data: data})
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
		data: map[string]any{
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
		data := map[string]any{
			"index":        declaration.Index(),
			"kind":         string(declaration.Kind()),
			"name":         declaration.Name(),
			"dependencies": nonNilStrings(declaration.Dependencies()),
		}
		switch declaration.Kind() {
		case tlps.DeclarationConst:
			data["declared_type"] = semanticType(declaration.DeclaredType())
			data["inferred_type"] = semanticType(declaration.InferredType())
			data["value_path"] = "/values/" + pathSegment(declaration.Name())
			if value := declaration.Value(); value != nil && value.Reference() != "" {
				data["reference"] = value.Reference()
			}
		case tlps.DeclarationType, tlps.DeclarationStruct, tlps.DeclarationEnum:
			data["declared_type"] = semanticType(declaration.DeclaredType())
			data["inferred_type"] = semanticType(declaration.InferredType())
		}
		records = append(records, semanticRecord{
			kind: "declaration",
			path: fmt.Sprintf("/declarations/%d", declaration.Index()),
			data: data,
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
		data := map[string]any{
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
			data = map[string]any{
				"kind":     "union",
				"name":     declaration.Name(),
				"branches": branches,
				"identity": typ.Identity(),
			}
			if typ.RequiresDiscriminator() {
				data["contract_version"] = discriminatorVersion
				data["discriminator_required"] = true
				data["discriminator_key"] = typ.DiscriminatorKey()
				data["branch_labels"] = discriminatorLabels(typ)
			}
		}
		*records = append(*records, semanticRecord{kind: "schema", path: "/types/" + pathSegment(declaration.Name()), data: data})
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
			data: map[string]any{
				"kind":     "struct",
				"name":     declaration.Name(),
				"identity": declaration.InferredType().Identity(),
				"fields":   nonNilStrings(fieldNames),
			},
		})
		for _, field := range fields {
			data := map[string]any{
				"name":        field.Name(),
				"type":        field.Type().String(),
				"required":    field.Required(),
				"optional":    field.Optional(),
				"has_default": field.HasDefault(),
			}
			if field.HasDefault() {
				defaultData, err := valueSummaryData(field.Default())
				if err != nil {
					return err
				}
				data["default"] = defaultData
			}
			*records = append(*records, semanticRecord{
				kind: "field",
				path: "/types/" + pathSegment(declaration.Name()) + "/fields/" + pathSegment(field.Name()),
				data: data,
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
			data: map[string]any{
				"kind":       "enum",
				"name":       declaration.Name(),
				"underlying": enum.UnderlyingType().String(),
				"identity":   declaration.InferredType().Identity(),
				"members":    nonNilStrings(memberNames),
			},
		})
		for i, member := range members {
			valueData, err := valueSummaryData(member.Value())
			if err != nil {
				return err
			}
			*records = append(*records, semanticRecord{
				kind: "enum-member",
				path: fmt.Sprintf("/types/%s/members/%d", pathSegment(declaration.Name()), i),
				data: map[string]any{"name": member.Name(), "value": valueData},
			})
		}
	}
	return nil
}

func appendValueRecords(records *[]semanticRecord, value *tlps.Value, path string, root bool) error {
	data, err := valueData(value, root || nestedDeclaredTypeIsObservable(value.DeclaredType()))
	if err != nil {
		return err
	}
	*records = append(*records, semanticRecord{kind: "value", path: path, data: data})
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

func valueData(value *tlps.Value, includeDeclared bool) (map[string]any, error) {
	if value == nil {
		return nil, fmt.Errorf("nil value in semantic record")
	}
	data := map[string]any{
		"category": string(value.Category()),
		"type":     semanticType(value.Type()),
	}
	if includeDeclared {
		if declared := value.DeclaredType(); declared != nil {
			data["declared_type"] = declared.String()
		}
	}
	switch value.Category() {
	case tlps.CategoryString:
		text, ok := value.StringValue()
		if !ok {
			return nil, fmt.Errorf("string value has no string data")
		}
		data["value"] = text
	case tlps.CategoryNumber:
		number, ok := value.NumberValue()
		if !ok {
			return nil, fmt.Errorf("number value has no number data")
		}
		canonical, err := number.Canonical()
		if err != nil {
			return nil, fmt.Errorf("canonicalize number %q: %w", number, err)
		}
		data["lexeme"] = number.String()
		data["canonical"] = canonical
	case tlps.CategoryBool:
		boolean, ok := value.BoolValue()
		if !ok {
			return nil, fmt.Errorf("bool value has no bool data")
		}
		data["value"] = boolean
	case tlps.CategoryArray:
		data["length"] = len(value.Children())
		if typ := value.Type(); typ != nil && typ.Kind() == tlps.TypeArray {
			data["mixed"] = typ.IsMixed()
		}
	case tlps.CategoryObject:
		data["keys"] = nonNilStrings(value.Keys())
		if typ := value.Type(); typ != nil && typ.Kind() == tlps.TypeMap {
			data["mixed"] = typ.IsMixed()
		}
	}
	addValueMetadata(data, value)
	return data, nil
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

func valueSummaryData(value *tlps.Value) (map[string]any, error) {
	if value == nil {
		return nil, fmt.Errorf("nil default or enum value in semantic record")
	}
	data := map[string]any{"category": string(value.Category())}
	switch value.Category() {
	case tlps.CategoryNull:
		data["type"] = semanticType(value.Type())
	case tlps.CategoryString:
		text, ok := value.StringValue()
		if !ok {
			return nil, fmt.Errorf("string summary has no string data")
		}
		data["value"] = text
	case tlps.CategoryNumber:
		number, ok := value.NumberValue()
		if !ok {
			return nil, fmt.Errorf("number summary has no number data")
		}
		canonical, err := number.Canonical()
		if err != nil {
			return nil, fmt.Errorf("canonicalize number %q: %w", number, err)
		}
		data["lexeme"] = number.String()
		data["canonical"] = canonical
	case tlps.CategoryBool:
		boolean, ok := value.BoolValue()
		if !ok {
			return nil, fmt.Errorf("bool summary has no bool data")
		}
		data["value"] = boolean
	case tlps.CategoryArray:
		data["type"] = semanticType(value.Type())
		data["length"] = len(value.Children())
		if typ := value.Type(); typ != nil && typ.Kind() == tlps.TypeArray {
			data["mixed"] = typ.IsMixed()
		}
	case tlps.CategoryObject:
		data["type"] = semanticType(value.Type())
		data["keys"] = nonNilStrings(value.Keys())
		if typ := value.Type(); typ != nil && typ.Kind() == tlps.TypeMap {
			data["mixed"] = typ.IsMixed()
		}
	}
	addValueMetadata(data, value)
	return data, nil
}

func addValueMetadata(data map[string]any, value *tlps.Value) {
	if enum := value.EnumName(); enum != "" {
		data["enum"] = enum
	}
	if member := value.EnumMember(); member != "" {
		data["member"] = member
	}
	if structure := value.StructName(); structure != "" {
		data["struct"] = structure
		if value.Reference() == "" {
			data["forced"] = value.IsForced()
			data["absent_fields"] = nonNilStrings(value.AbsentFields())
		}
	}
	if dynamic := value.DynamicType(); dynamic != nil && value.UnionBranch() != "" {
		data["dynamic_type"] = dynamic.String()
		data["union_branch"] = value.UnionBranch()
	}
	if reference := value.Reference(); reference != "" {
		data["reference"] = reference
	}
	if value.Origin() == "const reference" {
		data["origin"] = value.Origin()
	}
	if value.IsExtra() {
		data["extra"] = true
	}
	if discriminator := value.UnionDiscriminator(); discriminator != "" {
		data["discriminator"] = discriminator
		data["contract_version"] = discriminatorVersion
		data["discriminator_key"] = "$type"
		data["discriminator_position"] = positionData(value.UnionDiscriminatorPosition())
		data["selected_branch"] = selectedBranch(value)
		data["union_path"] = nonNilStrings(value.UnionPath())
	}
}

func discriminatorLabels(typ *tlps.Type) []string {
	labels := make([]string, 0)
	var visit func(*tlps.Type)
	visit = func(current *tlps.Type) {
		if current == nil {
			return
		}
		if current.Kind() == tlps.TypeAlias && current.Underlying() != nil && current.Underlying().Kind() == tlps.TypeUnion {
			visit(current.Underlying())
			return
		}
		if current.Kind() == tlps.TypeUnion {
			for _, branch := range current.Branches() {
				visit(branch)
			}
			return
		}
		if name := current.Name(); name != "" {
			labels = append(labels, name)
		}
	}
	visit(typ)
	return labels
}

func selectedBranch(value *tlps.Value) string {
	if dynamic := value.DynamicType(); dynamic != nil && dynamic.Name() != "" {
		return dynamic.Name()
	}
	return value.UnionBranch()
}

func positionData(position lexer.Position) map[string]any {
	return map[string]any{
		"line":   position.Line,
		"column": position.Column,
		"offset": position.Offset,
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
	var escaped strings.Builder
	for _, r := range value {
		switch r {
		case '~':
			escaped.WriteString("~0")
		case '/':
			escaped.WriteString("~1")
		default:
			if r < 0x20 {
				fmt.Fprintf(&escaped, "\\u%04x", r)
			} else {
				escaped.WriteRune(r)
			}
		}
	}
	return escaped.String()
}

func compareError(source []byte, actual error, expected errorExpectation) error {
	category := classifyError(actual)
	if category == "invalid-value" && isForwardReference(source, actual) {
		category = "forward-reference"
	}
	if category != expected.category {
		return fmt.Errorf("error category differs: expected %q, got %q (%v)", expected.category, category, actual)
	}
	var diagnostic tlps.Diagnostic
	var found bool
	if expected.fields["code"] || expected.fields["severity"] || expected.fields["phase"] || expected.fields["origin"] || expected.fields["path"] || expected.fields["cause"] || expected.fields["related"] || expected.fields["end_offset"] || expected.fields["end_line"] || expected.fields["end_column"] {
		diagnostic, found = diagnosticForExpectation(actual, expected)
	} else {
		diagnostic, found = diagnosticForCategory(actual, category)
	}
	if !found {
		return fmt.Errorf("error has no structured diagnostic: %v", actual)
	}
	if expected.fields["code"] && string(diagnostic.Code) != expected.code {
		return fmt.Errorf("error code differs: expected %q, got %q", expected.code, diagnostic.Code)
	}
	if expected.fields["severity"] && string(diagnostic.Severity) != expected.severity {
		return fmt.Errorf("error severity differs: expected %q, got %q", expected.severity, diagnostic.Severity)
	}
	if expected.fields["origin"] && diagnostic.Origin != expected.origin {
		return fmt.Errorf("error origin differs: expected %q, got %q", expected.origin, diagnostic.Origin)
	}
	if expected.fields["phase"] && string(diagnostic.Phase) != expected.phase {
		return fmt.Errorf("error phase differs: expected %q, got %q", expected.phase, diagnostic.Phase)
	}
	if expected.fields["path"] && diagnostic.Path != expected.path {
		return fmt.Errorf("error path differs: expected %q, got %q", expected.path, diagnostic.Path)
	}
	if expected.fields["cause"] && !matchesCause(actual, diagnostic.Cause, expected.cause) {
		return fmt.Errorf("error cause differs: expected %q", expected.cause)
	}
	line, column, ok := 0, 0, false
	// Prefer the structured diagnostic that produced the classified category so
	// multi-error wrappers still report the fixture-authoritative span.
	if found {
		line, column, ok = diagnostic.Line, diagnostic.Column, diagnostic.Line > 0 && diagnostic.Column > 0
		if !ok && diagnostic.PrimarySpan.Start.Line > 0 {
			line, column, ok = diagnostic.PrimarySpan.Start.Line, diagnostic.PrimarySpan.Start.Column, diagnostic.PrimarySpan.Start.Column > 0
		}
	}
	if !ok {
		line, column, ok = errorPosition(actual)
	}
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
	if found && diagnostic.PrimarySpan.Start.Offset >= 0 {
		offset = diagnostic.PrimarySpan.Start.Offset
	}
	if line != expected.line || column != expected.column || offset != expected.offset {
		return fmt.Errorf("error position differs: expected offset=%d line=%d column=%d, got offset=%d line=%d column=%d", expected.offset, expected.line, expected.column, offset, line, column)
	}
	if expected.fields["end_offset"] && diagnostic.PrimarySpan.End.Offset != expected.endOffset {
		return fmt.Errorf("error end offset differs: expected %d, got %d", expected.endOffset, diagnostic.PrimarySpan.End.Offset)
	}
	if expected.fields["end_line"] && diagnostic.PrimarySpan.End.Line != expected.endLine {
		return fmt.Errorf("error end line differs: expected %d, got %d", expected.endLine, diagnostic.PrimarySpan.End.Line)
	}
	if expected.fields["end_column"] && diagnostic.PrimarySpan.End.Column != expected.endColumn {
		return fmt.Errorf("error end column differs: expected %d, got %d", expected.endColumn, diagnostic.PrimarySpan.End.Column)
	}
	if expected.fields["related"] {
		if err := compareRelated(diagnostic.RelatedSpans, expected.related); err != nil {
			return err
		}
	}
	return nil
}

func diagnosticForExpectation(err error, expected errorExpectation) (tlps.Diagnostic, bool) {
	diagnostics := tlps.Diagnostics(err)
	if len(diagnostics) == 0 {
		return tlps.DiagnosticOf(err)
	}
	if expected.fields["code"] || expected.fields["severity"] || expected.fields["phase"] || expected.fields["origin"] || expected.fields["path"] || expected.fields["cause"] {
		for _, diagnostic := range diagnostics {
			if expected.fields["code"] && string(diagnostic.Code) != expected.code {
				continue
			}
			if expected.fields["phase"] && string(diagnostic.Phase) != expected.phase {
				continue
			}
			if expected.fields["severity"] && string(diagnostic.Severity) != expected.severity {
				continue
			}
			if expected.fields["origin"] && diagnostic.Origin != expected.origin {
				continue
			}
			if expected.fields["path"] && diagnostic.Path != expected.path {
				continue
			}
			if expected.fields["cause"] && !matchesCause(err, diagnostic.Cause, expected.cause) {
				continue
			}
			return diagnostic, true
		}
	}
	return diagnostics[0], true
}

// diagnosticForCategory selects the structured diagnostic whose message maps to
// category, falling back to the primary diagnostic.
func diagnosticForCategory(err error, category string) (tlps.Diagnostic, bool) {
	diagnostics := tlps.Diagnostics(err)
	if len(diagnostics) == 0 {
		return tlps.DiagnosticOf(err)
	}
	for _, diagnostic := range diagnostics {
		if classifyDiagnostic(diagnostic) == category {
			return diagnostic, true
		}
	}
	for _, diagnostic := range diagnostics {
		if classifyMessage(strings.ToLower(diagnostic.Message), diagnostic.Cause) == category {
			return diagnostic, true
		}
	}
	return diagnostics[0], true
}

func classifyDiagnostic(diagnostic tlps.Diagnostic) string {
	if diagnostic.Cause != nil {
		if category := classifyCause(diagnostic.Cause, diagnostic.Cause); category != "" {
			return category
		}
	}
	switch diagnostic.Code {
	case tlps.CodeInvalidUTF8:
		return "invalid-utf8"
	case tlps.CodeBOM:
		return "bom"
	case tlps.CodeNUL:
		return "nul"
	case tlps.CodeNonASCIIIdentifier:
		return "non-ascii-identifier"
	case tlps.CodeUnterminatedString:
		return "unterminated-string"
	case tlps.CodeUnterminatedComment:
		return "unterminated-comment"
	case tlps.CodeUnescapedControl:
		return "unescaped-control"
	case tlps.CodeNonScalarEscape:
		return "non-scalar-escape"
	case tlps.CodeInvalidNumericEscape:
		return "invalid-numeric-escape"
	case tlps.CodeTruncatedNumericEscape:
		return "truncated-numeric-escape"
	case tlps.CodeTruncatedEscape:
		return "truncated-escape"
	case tlps.CodeUnknownEscape:
		return "unknown-escape"
	case tlps.CodeInvalidNumber:
		return "invalid-number"
	case tlps.CodeEmptyInference:
		return "empty-inference"
	case tlps.CodeTypeArity:
		return "type-arity"
	case tlps.CodeTypeMismatch:
		return "type-mismatch"
	case tlps.CodeNumericRange:
		return "numeric-range"
	case tlps.CodeDuplicateEnumMember:
		return "duplicate-enum-member"
	case tlps.CodeDuplicateDeclaration:
		return "duplicate-declaration"
	case tlps.CodeDuplicateField:
		return "duplicate-field"
	case tlps.CodeDuplicateKey:
		return "duplicate-key"
	case tlps.CodeDuplicateUnionBranch:
		return "duplicate-union-branch"
	case tlps.CodeUnknownType:
		return "unknown-type"
	case tlps.CodeReservedName:
		return "reserved-name"
	case tlps.CodeUnknownStruct:
		return "unknown-struct"
	case tlps.CodeUnknownReference:
		return "invalid-value"
	case tlps.CodeInvalidObjectKey:
		if diagnostic.Cause == nil {
			return "reserved-object-key"
		}
		return "unknown-field"
	case tlps.CodeMissingRequiredField:
		return "missing-required-field"
	case tlps.CodeStructConstConflict:
		return "struct-const-conflict"
	case tlps.CodeInvalidOptional:
		return "invalid-optional"
	case tlps.CodeRecursion:
		return "unguarded-recursion"
	case tlps.CodeUnionNoMatch:
		return "type-mismatch"
	case tlps.CodeUnionAmbiguous:
		return "ambiguous-type"
	case tlps.CodeDiscriminator:
		return "invalid-discriminator"
	case tlps.CodeInputLimit, tlps.CodeLimit, tlps.CodeTokenLimit, tlps.CodeOutputLimit, tlps.CodeDiagnosticLimit, tlps.CodeDiagnosticTruncated, tlps.CodeValidationLimit, tlps.CodeUnionLimit, tlps.CodeReferenceLimit:
		return "resource-limit"
	case tlps.CodeInvalidValue:
		return "invalid-value"
	case tlps.CodeSyntax:
		return "invalid-declaration"
	default:
		return ""
	}
}

func matchesCause(err error, cause error, expected string) bool {
	if expected == "" {
		return cause == nil
	}
	causes := map[string]error{
		"ErrDuplicateStructDefinition": tlps.ErrDuplicateStructDefinition,
		"ErrDuplicateField":           tlps.ErrDuplicateField,
		"ErrUnknownField":             tlps.ErrUnknownField,
		"ErrUnknownStruct":            tlps.ErrUnknownStruct,
		"ErrStructConstConflict":      tlps.ErrStructConstConflict,
		"ErrDuplicateKey":             tlps.ErrDuplicateKey,
		"ErrDuplicateDeclaration":     tlps.ErrDuplicateDeclaration,
		"ErrDuplicateEnumMember":      tlps.ErrDuplicateEnumMember,
		"ErrUnknownType":              tlps.ErrUnknownType,
		"ErrUnknownReference":         tlps.ErrUnknownReference,
		"ErrTypeArity":                tlps.ErrTypeArity,
		"ErrTypeDepth":                tlps.ErrTypeDepth,
		"ErrTypeMismatch":             tlps.ErrTypeMismatch,
		"ErrNumericRange":             tlps.ErrNumericRange,
		"ErrEmptyInference":           tlps.ErrEmptyInference,
		"ErrInvalidOptional":           tlps.ErrInvalidOptional,
		"ErrInvalidOptionalDefault":    tlps.ErrInvalidOptionalDefault,
		"ErrAmbiguousType":             tlps.ErrAmbiguousType,
		"ErrMissingRequiredField":      tlps.ErrMissingRequiredField,
		"ErrUnguardedRecursion":        tlps.ErrUnguardedRecursion,
		"ErrDuplicateBranch":            tlps.ErrDuplicateBranch,
		"ErrUnionNoMatch":               tlps.ErrUnionNoMatch,
		"ErrInvalidDiscriminator":       tlps.ErrInvalidDiscriminator,
		"ErrUnknownDiscriminator":       tlps.ErrUnknownDiscriminator,
		"ErrDiscriminatorMismatch":      tlps.ErrDiscriminatorMismatch,
		"ErrDiagnosticLimit":            tlps.ErrDiagnosticLimit,
	}
	want, ok := causes[expected]
	if !ok {
		return false
	}
	if cause != nil && errors.Is(cause, want) {
		return true
	}
	return errors.Is(err, want)
}

func compareRelated(actual []tlps.RelatedSpan, encoded string) error {
	var expected []struct {
		Offset    int    `json:"offset"`
		EndOffset int    `json:"end_offset"`
		Line      int    `json:"line"`
		Column    int    `json:"column"`
		EndLine   int    `json:"end_line"`
		EndColumn int    `json:"end_column"`
		Label     string `json:"label"`
	}
	if err := json.Unmarshal([]byte(encoded), &expected); err != nil {
		return fmt.Errorf("invalid related diagnostic expectation: %w", err)
	}
	if len(actual) != len(expected) {
		return fmt.Errorf("related span count differs: expected %d, got %d", len(expected), len(actual))
	}
	for i := range expected {
		span := actual[i].Span
		want := expected[i]
		if span.Start.Offset != want.Offset || span.End.Offset != want.EndOffset || span.Start.Line != want.Line || span.Start.Column != want.Column || span.End.Line != want.EndLine || span.End.Column != want.EndColumn || actual[i].Label != want.Label {
			return fmt.Errorf("related span %d differs", i)
		}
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
	return byteOffset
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
	// Collect every diagnostic message. Parser recovery often emits a generic
	// "expected ..." / "missing ..." note before the underlying scanner failure
	// (BOM, non-ASCII identifier). Spec fixtures classify the specific cause.
	messages := []string{strings.ToLower(err.Error())}
	var cause error
	if diagnostics := tlps.Diagnostics(err); len(diagnostics) > 0 {
		messages = messages[:0]
		for _, diagnostic := range diagnostics {
			if diagnostic.Message != "" {
				messages = append(messages, strings.ToLower(diagnostic.Message))
			}
			if cause == nil && diagnostic.Cause != nil {
				cause = diagnostic.Cause
			}
		}
		if len(messages) == 0 {
			messages = append(messages, strings.ToLower(err.Error()))
		}
	} else if diagnostic, ok := tlps.DiagnosticOf(err); ok {
		if diagnostic.Message != "" {
			messages = []string{strings.ToLower(diagnostic.Message)}
		}
		cause = diagnostic.Cause
	}

	// Prefer message-specific categories that would otherwise lose to a broader
	// matching cause (enum member vs type-mismatch) or to recovery notes
	// (illegal character vs expected-literal-value).
	for _, message := range messages {
		switch {
		case strings.Contains(message, "value is not a declared member of enum"):
			return "enum-value-mismatch"
		case strings.Contains(message, "illegal character"):
			// Scanner-rejected bytes other than leading '+'/'.' (rewritten to
			// invalid-number) are declaration/syntax failures such as `string?`.
			return "invalid-declaration"
		}
	}

	// Prefer the most specific category among all diagnostics so a trailing
	// scanner BOM/non-ASCII note wins over an earlier recovery "expected" note.
	best := ""
	bestRank := -1
	if category := classifyCause(cause, err); category != "" {
		best, bestRank = category, categoryRank(category)
	}
	for _, message := range messages {
		category := classifyMessage(message, nil)
		if category == "" {
			continue
		}
		if rank := categoryRank(category); rank > bestRank {
			best, bestRank = category, rank
		}
	}
	return best
}

func classifyCause(cause, err error) string {
	causes := []struct {
		cause    error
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
		{tlps.ErrUnknownReference, "invalid-value"},
		{tlps.ErrReservedName, "reserved-name"},
		{tlps.ErrDefaultTarget, "default-target"},
		{tlps.ErrDefaultNotFinal, "default-not-final"},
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
		{tlps.ErrUnknownDiscriminator, "unknown-discriminator"},
		{tlps.ErrDiscriminatorMismatch, "discriminator-mismatch"},
	}
	for _, entry := range causes {
		if cause != nil && errors.Is(cause, entry.cause) {
			return entry.category
		}
		if cause == nil && errors.Is(err, entry.cause) {
			return entry.category
		}
	}
	return ""
}

func classifyMessage(message string, cause error) string {
	if cause != nil {
		if category := classifyCause(cause, cause); category != "" {
			return category
		}
	}
	if strings.Contains(message, "value is not a declared member of enum") {
		return "enum-value-mismatch"
	}
	switch {
	case strings.Contains(message, "input exceeds configured limit"),
		strings.Contains(message, "limit exceeded"),
		strings.Contains(message, "exceeds configured limit"),
		strings.Contains(message, "maximum object entry count exceeded"),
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
	case strings.Contains(message, "illegal character"):
		return "invalid-declaration"
	case strings.Contains(message, "enum members require semicolon"):
		return "enum-separator"
	case strings.Contains(message, "default declaration must be the final"):
		return "default-not-final"
	case strings.Contains(message, "default target"):
		return "default-target"
	case strings.Contains(message, "conflicts with a built-in"):
		return "reserved-name"
	case strings.Contains(message, "expected map key, got") && containsReservedToken(message):
		return "reserved-object-key"
	case strings.Contains(message, "expected ,, got"):
		return "missing-comma"
	case strings.Contains(message, "expected literal value"):
		return "invalid-value"
	case strings.Contains(message, "expected "),
		strings.HasPrefix(message, "missing "):
		return "invalid-declaration"
	}
	return ""
}

// categoryRank prefers specific lexical and semantic categories over generic
// recovery classifications when multiple diagnostics are present.
func categoryRank(category string) int {
	switch category {
	case "bom", "nul", "invalid-utf8", "non-ascii-identifier",
		"unterminated-string", "unterminated-comment", "unescaped-control",
		"non-scalar-escape", "invalid-numeric-escape", "truncated-numeric-escape",
		"truncated-escape", "unknown-escape", "invalid-number":
		return 100
	case "type-mismatch", "numeric-range", "enum-value-mismatch",
		"duplicate-struct", "duplicate-field", "duplicate-key", "duplicate-declaration",
		"duplicate-enum-member", "duplicate-union-branch", "unknown-field", "unknown-struct",
		"unknown-type", "struct-const-conflict", "type-arity", "empty-inference",
		"invalid-optional", "invalid-optional-default", "ambiguous-type",
		"missing-required-field", "unguarded-recursion", "invalid-discriminator",
		"unknown-discriminator", "discriminator-mismatch",
		"resource-limit", "enum-separator", "default-not-final", "default-target",
		"reserved-name", "reserved-object-key", "missing-comma", "forward-reference":
		return 80
	case "invalid-value":
		return 40
	case "invalid-declaration":
		return 20
	default:
		return 0
	}
}

func containsReservedToken(message string) bool {
	for _, token := range []string{"const", "struct", "type", "enum", "default", "true", "false", "null"} {
		if strings.Contains(message, "got "+token) {
			return true
		}
	}
	return false
}

func readExpectedError(path string) (errorExpectation, error) {
	var expected errorExpectation
	data, err := os.ReadFile(path)
	if err != nil {
		return expected, fmt.Errorf("read error companion file: %w", err)
	}
	fields := make(map[string]string)
	for lineNumber, line := range strings.Split(string(data), "\n") {
		if strings.TrimSpace(line) == "" {
			continue
		}
		parts := strings.SplitN(line, "=", 2)
		if len(parts) != 2 || strings.TrimSpace(parts[0]) == "" {
			return expected, fmt.Errorf("invalid error companion file %s line %d", filepath.Base(path), lineNumber+1)
		}
		key := strings.TrimSpace(parts[0])
		if _, exists := fields[key]; exists {
			return expected, fmt.Errorf("error companion file %s repeats %s", filepath.Base(path), key)
		}
		switch key {
		case "category", "code", "severity", "phase", "origin", "offset", "end_offset", "line", "column", "end_line", "end_column", "path", "cause", "related":
		default:
			return expected, fmt.Errorf("error companion file %s has unsupported field %s", filepath.Base(path), key)
		}
		fields[key] = strings.TrimSpace(parts[1])
	}
	if fields["category"] == "" {
		return expected, fmt.Errorf("error companion file %s is missing category", filepath.Base(path))
	}
	expected.category = fields["category"]
	expected.code = fields["code"]
	expected.severity = fields["severity"]
	expected.phase = fields["phase"]
	expected.origin = fields["origin"]
	expected.path = fields["path"]
	expected.cause = fields["cause"]
	expected.related = fields["related"]
	expected.fields = make(map[string]bool, len(fields))
	for _, key := range []string{"code", "severity", "phase", "origin", "path", "cause", "related", "end_offset", "end_line", "end_column"} {
		if _, ok := fields[key]; ok {
			expected.fields[key] = true
		}
	}
	for _, key := range []string{"offset", "line", "column", "end_offset", "end_line", "end_column"} {
		valueText, present := fields[key]
		if !present {
			if strings.HasPrefix(key, "end_") {
				continue
			}
			return expected, fmt.Errorf("error companion file %s is missing %s", filepath.Base(path), key)
		}
		if valueText == "" {
			return expected, fmt.Errorf("error companion file %s is missing %s", filepath.Base(path), key)
		}
		value, err := strconv.Atoi(valueText)
		if err != nil {
			return expected, fmt.Errorf("error companion file %s has invalid %s: %w", filepath.Base(path), key, err)
		}
		switch key {
		case "offset":
			expected.offset = value
		case "end_offset":
			expected.endOffset = value
		case "line":
			expected.line = value
		case "column":
			expected.column = value
		case "end_line":
			expected.endLine = value
		case "end_column":
			expected.endColumn = value
		}
	}
	endFields := 0
	for _, key := range []string{"end_offset", "end_line", "end_column"} {
		if _, ok := fields[key]; ok {
			endFields++
		}
	}
	if endFields != 0 && endFields != 3 {
		return expected, fmt.Errorf("error companion file %s must provide all end position fields", filepath.Base(path))
	}
	if expected.offset < 0 || expected.line < 1 || expected.column < 1 {
		return expected, fmt.Errorf("error companion file %s has a non-positive position", filepath.Base(path))
	}
	if expected.fields["end_offset"] && (expected.endOffset < 0 || expected.endLine < 1 || expected.endColumn < 1) {
		return expected, fmt.Errorf("error companion file %s has a non-positive end position", filepath.Base(path))
	}
	return expected, nil
}

func parseLimits(path string, limits tlps.Limits) (tlps.Limits, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		return limits, fmt.Errorf("read limits companion file: %w", err)
	}
	seen := make(map[string]struct{})
	for lineNumber, line := range strings.Split(string(data), "\n") {
		line = strings.TrimSpace(line)
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		parts := strings.SplitN(line, "=", 2)
		if len(parts) != 2 {
			return limits, fmt.Errorf("invalid limits companion file %s line %d", filepath.Base(path), lineNumber+1)
		}
		key := strings.TrimSpace(parts[0])
		if key == "" {
			return limits, fmt.Errorf("invalid limits companion file %s line %d", filepath.Base(path), lineNumber+1)
		}
		canonicalKey := key
		switch key {
		case "max_reference_work":
			canonicalKey = "max_const_reference_work"
		case "max_diagnostic_records":
			canonicalKey = "max_diagnostics"
		}
		if _, exists := seen[canonicalKey]; exists {
			return limits, fmt.Errorf("limits companion file %s has ambiguous or repeated %s", filepath.Base(path), key)
		}
		seen[canonicalKey] = struct{}{}
		valueText := strings.TrimSpace(parts[1])
		switch key {
		case "max_input_bytes":
			value, ok := parseCompanionLimit(valueText, 64)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxInputBytes = value
		case "max_output_bytes":
			value, ok := parseCompanionLimit(valueText, 64)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxOutputBytes = value
		case "max_depth":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxDepth = int(value)
		case "max_tokens":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxTokens = int(value)
		case "max_type_depth":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxTypeDepth = int(value)
		case "max_type_nodes":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxTypeNodes = int(value)
		case "max_declarations":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxDeclarations = int(value)
		case "max_identifier_bytes":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxIdentifierBytes = int(value)
		case "max_struct_fields":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxStructFields = int(value)
		case "max_map_entries":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxMapEntries = int(value)
		case "max_array_entries":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxArrayEntries = int(value)
		case "max_string_bytes":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxStringBytes = int(value)
		case "max_key_bytes":
			value, ok := parseCompanionLimit(valueText, 64)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxKeyBytes = value
		case "max_value_nodes":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxValueNodes = int(value)
		case "max_enum_members":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxEnumMembers = int(value)
		case "max_union_branches":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxUnionBranches = int(value)
		case "max_total_struct_fields":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxTotalStructFields = int(value)
		case "max_total_enum_members":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxTotalEnumMembers = int(value)
		case "max_total_union_branches":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxTotalUnionBranches = int(value)
		case "max_total_array_entries":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxTotalArrayEntries = int(value)
		case "max_total_map_entries":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxTotalMapEntries = int(value)
		case "max_const_reference_work", "max_reference_work":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			if key == "max_reference_work" { limits.MaxReferenceWork, limits.MaxConstReferenceWork = int(value), int(value) } else { limits.MaxConstReferenceWork, limits.MaxReferenceWork = int(value), int(value) }
		case "max_validation_work":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxValidationWork = int(value)
		case "max_union_work":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxUnionWork = int(value)
		case "max_diagnostics", "max_diagnostic_records":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			if key == "max_diagnostic_records" { limits.MaxDiagnosticRecords, limits.MaxDiagnostics = int(value), int(value) } else { limits.MaxDiagnostics, limits.MaxDiagnosticRecords = int(value), int(value) }
		case "max_related_spans":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxRelatedSpans = int(value)
		case "max_conversion_nodes":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxConversionNodes = int(value)
		case "max_number_digits":
			value, ok := parseCompanionLimit(valueText, strconv.IntSize)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxNumberDigits = int(value)
		case "max_number_exponent":
			value, ok := parseCompanionLimit(valueText, 64)
			if !ok { return limits, invalidLimitLine(path, lineNumber+1) }
			limits.MaxNumberExponent = value
		default:
			return limits, fmt.Errorf("unknown limit %q in %s", key, filepath.Base(path))
		}
	}
	return limits, nil
}

func parseCompanionLimit(value string, bits int) (int64, bool) {
	if value == "" || strings.HasPrefix(value, "-") {
		return 0, false
	}
	parsed, err := strconv.ParseInt(value, 10, bits)
	if err != nil || parsed < 0 {
		return 0, false
	}
	return parsed, true
}

func invalidLimitLine(path string, line int) error {
	return fmt.Errorf("invalid limits companion file %s line %d", filepath.Base(path), line)
}
