package tlps

import (
	"errors"
	"reflect"
	"strings"
	"testing"

	"github.com/nathansandev/tlps/go/lexer"
	"github.com/nathansandev/tlps/go/resolver"
)

func TestResolvePipelineMaterializesDocumentAndMetadata(t *testing.T) {
	source := []byte("type Text = string;\nstruct Point { x: int32 = 0; y: int32 }\nconst label: Text = \"ready\";\nconst point = Point{y = 3};\ndefault point;")
	document, err := resolvePipeline(source, DefaultLimits())
	if err != nil {
		t.Fatalf("resolvePipeline: %v", err)
	}

	if got := document.Names(); len(got) != 2 || got[0] != "label" || got[1] != "point" {
		t.Fatalf("names = %#v, want source order", got)
	}
	if name, ok := document.DefaultName(); !ok || name != "point" {
		t.Fatalf("default = %q, %v", name, ok)
	}
	if got := document.Declarations(); len(got) != 5 || got[0].Kind() != DeclarationType || got[3].Kind() != DeclarationConst {
		t.Fatalf("declarations = %#v", got)
	}

	text := document.Schema().Lookup("Text")
	if text == nil || text.Kind() != TypeAlias || text.Underlying() != BuiltinType("string") {
		t.Fatalf("alias materialization = %#v", text)
	}
	pointType := document.Schema().Lookup("Point")
	pointDeclaration := document.Schema().Declaration("Point")
	if pointType == nil || pointDeclaration == nil || pointType != pointDeclaration.InferredType() {
		t.Fatal("nominal struct identity was not memoized")
	}
	if fields := pointDeclaration.Struct().Fields(); len(fields) != 2 || fields[0].Type() != BuiltinType("int32") || !fields[0].HasDefault() {
		t.Fatalf("struct fields = %#v", fields)
	}

	value := document.Value("point")
	if value == nil || value.StructName() != "Point" || value.Position().Line != 4 || value.Span().Start.Offset != strings.Index(string(source), "Point{y") {
		t.Fatalf("value metadata = %#v", value)
	}
	if !value.FieldPresent("x") || !value.FieldPresent("y") || value.Child("x").NumberLexeme() != "0" {
		t.Fatalf("struct value fields were not materialized: %#v", value)
	}
}

func TestResolvePipelineMemoizesRecursiveTypesAndReferenceMetadata(t *testing.T) {
	source := "struct Node { value: int32; next: optional<Node> } const root = Node{value = 1};"
	document, err := resolvePipelineString(source, DefaultLimits())
	if err != nil {
		t.Fatalf("resolvePipelineString: %v", err)
	}
	node := document.Schema().Lookup("Node")
	field := document.Schema().Declaration("Node").Struct().Fields()[1]
	arguments := field.Type().Arguments()
	if len(arguments) != 1 || arguments[0] != node {
		t.Fatalf("recursive nominal identity lost: field=%v node=%v", field.Type(), node)
	}
	if document.Value("root").Type() != node {
		t.Fatalf("struct value type = %v, want %v", document.Value("root").Type(), node)
	}

	refSource := "const base = [1]; const copy = base;"
	referenced, err := resolvePipelineString(refSource, DefaultLimits())
	if err != nil {
		t.Fatalf("reference pipeline: %v", err)
	}
	if got := referenced.Value("copy"); got == nil || got.Reference() != "base" || got.Position().Column != strings.LastIndex(refSource, "base")+1 {
		t.Fatalf("reference metadata = %#v", got)
	}
}

func TestResolvePipelineMaterializesEnumsAndUnions(t *testing.T) {
	document, err := resolvePipelineString("enum Mode: string { dev = \"dev\"; prod = \"prod\"; } type Choice = string | number; const mode: Mode = \"dev\";", DefaultLimits())
	if err != nil {
		t.Fatalf("resolvePipelineString: %v", err)
	}
	mode := document.Schema().Declaration("Mode")
	if mode == nil || mode.Enum() == nil || len(mode.Enum().Members()) != 2 || mode.Enum().Members()[0].Name() != "dev" {
		t.Fatalf("enum materialization = %#v", mode)
	}
	if value := document.Value("mode"); value == nil || value.EnumName() != "Mode" || value.EnumMember() != "dev" {
		t.Fatalf("enum value metadata = %#v", value)
	}
	choice := document.Schema().Lookup("Choice")
	if choice == nil || choice.Kind() != TypeUnion || len(choice.Branches()) != 2 || choice.Branches()[0] != BuiltinType("string") || choice.Branches()[1] != BuiltinType("number") {
		t.Fatalf("union materialization = %#v", choice)
	}
}

func TestResolvePipelinePropagatesDiscriminatorRequirementThroughAliases(t *testing.T) {
	source := `type TextMap = map<string>; type NumberMap = map<number>; type Choice = TextMap | NumberMap; type Alias = Choice; const choice: Alias = {"$type": "TextMap", key: "value"};`
	document, err := Parse([]byte(source))
	if err != nil {
		t.Fatalf("Parse: %v", err)
	}
	choice := document.Schema().Lookup("Choice")
	alias := document.Schema().Lookup("Alias")
	if choice == nil || alias == nil || !choice.RequiresDiscriminator() || !alias.RequiresDiscriminator() {
		t.Fatalf("discriminator metadata = choice=%v alias=%v", choice, alias)
	}
	if alias.DiscriminatorKey() != "$type" {
		t.Fatalf("alias discriminator key = %q, want $type", alias.DiscriminatorKey())
	}

	invalid := strings.Replace(source, `{"$type": "TextMap", key: "value"}`, `{key: "value"}`, 1)
	if _, err := Parse([]byte(invalid)); err == nil || !errors.Is(err, ErrInvalidDiscriminator) {
		t.Fatalf("missing discriminator error = %v", err)
	}
}

func TestResolvePipelinePreservesInferredFieldDeclaredTypeContract(t *testing.T) {
	source := []byte(`struct Inferred { value = 0 } struct Explicit { value: int32 = 0 } const inferred = Inferred{value = 1}; const explicit = Explicit{value = 1};`)
	document, err := ParseWithLimits(source, DefaultLimits())
	if err != nil {
		t.Fatalf("ParseWithLimits: %v", err)
	}
	if value := document.Value("inferred").Child("value"); value == nil || value.DeclaredType() != nil {
		t.Fatalf("inferred field declared type = %#v, want nil", value)
	}
	if value := document.Value("explicit").Child("value"); value == nil || value.DeclaredType() == nil || value.DeclaredType().String() != "int32" {
		t.Fatalf("explicit field declared type = %#v, want int32", value)
	}
}

func TestResolvePipelineMapsDiagnosticsWithContext(t *testing.T) {
	document, err := resolvePipelineString("const value = missing;", DefaultLimits())
	if document != nil || err == nil {
		t.Fatalf("resolvePipeline result = %v, err = %v", document, err)
	}
	diagnostic, ok := DiagnosticOf(err)
	if !ok || diagnostic.Code != CodeUnknownReference || diagnostic.Phase != PhaseResolution {
		t.Fatalf("diagnostic = %#v", diagnostic)
	}
	if diagnostic.Line != 1 || diagnostic.Column == 0 || !strings.Contains(err.Error(), "const value = missing;") || !strings.Contains(err.Error(), "^") {
		t.Fatalf("diagnostic context = %v", err)
	}
}

func TestResolvePipelineLimitsAdaptWithoutChangingPublicLimits(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxInputBytes = 4
	if _, err := resolvePipeline([]byte("const value = 1;"), limits); err == nil {
		t.Fatal("expected input limit error")
	} else if diagnostic, ok := DiagnosticOf(err); !ok || diagnostic.Code != CodeInputLimit {
		t.Fatalf("input limit diagnostic = %#v", err)
	}
}

// The root publication check rejects parser, AST, and resolver records. The
// lexer Position and Span types are intentionally accepted because the
// lossless lexer owns the folded source-location primitive retained by the
// public root records; syntax trees and resolver DTOs remain forbidden.
func TestResolvePipelinePublishedRecordsExcludeSyntaxStageTypes(t *testing.T) {
	document, err := ParseWithLimits([]byte("const value = { nested: [1, 2] };"), DefaultLimits())
	if err != nil {
		t.Fatalf("resolvePipelineString: %v", err)
	}
	assertNoStageTypes(t, reflect.TypeOf(document), make(map[reflect.Type]bool))
}

func TestPublicPositionContractUsesLexerPosition(t *testing.T) {
	document, err := Parse([]byte("const value = 1;"))
	if err != nil {
		t.Fatalf("Parse: %v", err)
	}
	value := document.Value("value")
	if value == nil {
		t.Fatal("value declaration was not published")
	}
	acceptLexerPosition := func(lexer.Position) {}
	acceptLexerPosition(value.Position())
	if got, want := reflect.TypeOf(value.Position()), reflect.TypeOf(lexer.Position{}); got != want {
		t.Fatalf("public Position type = %v, want %v", got, want)
	}
}

func assertNoStageTypes(t *testing.T, typ reflect.Type, seen map[reflect.Type]bool) {
	t.Helper()
	if typ == nil {
		return
	}
	if seen[typ] {
		return
	}
	seen[typ] = true
	if strings.Contains(typ.PkgPath(), "/parser") || strings.Contains(typ.PkgPath(), "/ast") || strings.Contains(typ.PkgPath(), "/resolver") {
		t.Fatalf("published root record retains syntax stage type %v", typ)
	}
	switch typ.Kind() {
	case reflect.Pointer, reflect.Slice, reflect.Array:
		assertNoStageTypes(t, typ.Elem(), seen)
	case reflect.Map:
		assertNoStageTypes(t, typ.Key(), seen)
		assertNoStageTypes(t, typ.Elem(), seen)
	case reflect.Struct:
		for index := 0; index < typ.NumField(); index++ {
			assertNoStageTypes(t, typ.Field(index).Type, seen)
		}
	}
}

func TestLayeredPipelineRepresentativeDiagnostics(t *testing.T) {
	cases := []struct {
		name    string
		source  string
		message string
		code    DiagnosticCode
	}{
		{name: "unknown value reference", source: `const x = y;`, message: `expected literal value, got ident ("y")`, code: CodeUnknownReference},
		{name: "missing value", source: `const x = ;`, message: `expected literal value`, code: CodeInvalidValue},
		{name: "missing object comma", source: `const x = {a: 1 b: 2};`, message: `expected ,, got IDENT`, code: CodeSyntax},
		{name: "reserved object key", source: `const value = { default: 1 };`, message: `expected map key, got DEFAULT`, code: CodeInvalidObjectKey},
		{name: "default finality", source: `const x = 1; default x; const y = 2`, message: `default declaration must be the final declaration`, code: CodeDefaultTarget},
		{name: "plus numeric start", source: `const x = +1;`, message: `got illegal ("+")`, code: CodeInvalidNumber},
		{name: "leading dot numeric start", source: `const x = .5;`, message: `got illegal (".")`, code: CodeInvalidNumber},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			_, err := ParseWithLimits([]byte(tc.source), DefaultLimits())
			if err == nil || !strings.Contains(err.Error(), tc.message) {
				t.Fatalf("error=%v want message containing %q", err, tc.message)
			}
			diagnostic, ok := DiagnosticOf(err)
			if !ok || diagnostic.Code != tc.code {
				t.Fatalf("diagnostic=%#v want code %s", diagnostic, tc.code)
			}
		})
	}
}

func TestLayeredPipelineDiagnosticPathMaterialization(t *testing.T) {
	tests := []struct {
		name       string
		source     string
		wantPath   string
		wantOffset int
	}{
		{
			name:       "root numeric range keeps values root",
			source:     `const x: uint8 = 256;`,
			wantPath:   "/values/x",
			wantOffset: strings.Index(`const x: uint8 = 256;`, "256"),
		},
		{
			name:       "forward reference keeps values root",
			source:     `const copy = later; const later = 1;`,
			wantPath:   "/values/copy",
			wantOffset: strings.Index(`const copy = later; const later = 1;`, "later"),
		},
		{
			name:       "nested struct field keeps values root",
			source:     "struct Point { x: int32; }\nconst p = Point{z = 1};",
			wantPath:   "/values/p/z",
			wantOffset: strings.LastIndex("struct Point { x: int32; }\nconst p = Point{z = 1};", "z"),
		},
		{
			name:       "shared array-index diagnostic keeps values root",
			source:     `const values: array<int32> = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, "bad"];`,
			wantPath:   "/values/values/10",
			wantOffset: strings.Index(`const values: array<int32> = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, "bad"];`, `"bad"`) + 1,
		},
		{
			name:       "array type mismatch materializes document path",
			source:     `const items: array<int32> = [true];`,
			wantPath:   "/values/items/0",
			wantOffset: strings.Index(`const items: array<int32> = [true];`, `[`),
		},
	}

	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			_, err := ParseWithLimits([]byte(test.source), DefaultLimits())
			if err == nil {
				t.Fatal("expected diagnostic")
			}
			diagnostic, ok := DiagnosticOf(err)
			if !ok {
				t.Fatalf("missing diagnostic: %v", err)
			}
			if diagnostic.Path != test.wantPath {
				t.Fatalf("diagnostic path = %q, want %q", diagnostic.Path, test.wantPath)
			}
			if diagnostic.PrimarySpan.Start.Offset != test.wantOffset {
				t.Fatalf("diagnostic offset = %d, want %d", diagnostic.PrimarySpan.Start.Offset, test.wantOffset)
			}
		})
	}
}

// Nested non-string mismatches point at the array '[', while string array
// elements keep the document-rooted path and first-content-byte anchor.
func TestLayeredPipelineArrayTypeMismatchAnchors(t *testing.T) {
	const typeMismatchSrc = `const x: array<string> = [1];`
	_, err := ParseWithLimits([]byte(typeMismatchSrc), DefaultLimits())
	if err == nil {
		t.Fatal("expected type-mismatch diagnostic")
	}
	diagnostic, ok := DiagnosticOf(err)
	if !ok || diagnostic.Code != CodeTypeMismatch {
		t.Fatalf("diagnostic = %#v, want type-mismatch", diagnostic)
	}
	bracket := strings.IndexByte(typeMismatchSrc, '[')
	if diagnostic.PrimarySpan.Start.Offset != bracket ||
		diagnostic.PrimarySpan.Start.Line != 1 ||
		diagnostic.PrimarySpan.Start.Column != bracket+1 {
		t.Fatalf("type-mismatch position = %#v, want '[' at offset %d", diagnostic.PrimarySpan.Start, bracket)
	}

	const arrayIndexSrc = `const values: array<int32> = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, "bad"];`
	_, err = ParseWithLimits([]byte(arrayIndexSrc), DefaultLimits())
	if err == nil {
		t.Fatal("expected array-index type-mismatch diagnostic")
	}
	diagnostic, ok = DiagnosticOf(err)
	if !ok || diagnostic.Code != CodeTypeMismatch {
		t.Fatalf("diagnostic = %#v, want type-mismatch", diagnostic)
	}
	if diagnostic.Path != "/values/values/10" {
		t.Fatalf("path = %q, want %q", diagnostic.Path, "/values/values/10")
	}
	content := strings.Index(arrayIndexSrc, `"bad"`) + 1
	if diagnostic.PrimarySpan.Start.Offset != content ||
		diagnostic.PrimarySpan.Start.Line != 1 ||
		diagnostic.PrimarySpan.Start.Column != content+1 {
		t.Fatalf("array-index position = %#v, want content at offset %d", diagnostic.PrimarySpan.Start, content)
	}
}

// Spec fixtures for string lexical errors (unknown-escape, surrogate-escape,
// out-of-range-escape, invalid-numeric-escape, unescaped-control) point at the
// opening quote, not the interior offending byte. Keep this root test aligned.
func TestLayeredPipelineStringDiagnosticUsesOffendingByte(t *testing.T) {
	source := `const value = "\q";`
	_, err := ParseWithLimits([]byte(source), DefaultLimits())
	if err == nil {
		t.Fatal("expected string diagnostic")
	}
	diagnostic, ok := DiagnosticOf(err)
	if !ok {
		t.Fatalf("missing diagnostic: %v", err)
	}
	want := strings.Index(source, `"`)
	if diagnostic.PrimarySpan.Start.Offset != want {
		t.Fatalf("diagnostic offset=%d want %d (opening quote per spec fixtures)", diagnostic.PrimarySpan.Start.Offset, want)
	}
}

func TestLayeredPipelineCarriesTypedLexicalMetadata(t *testing.T) {
	source := "const value = \"\\q\";"
	_, err := ParseWithLimits([]byte(source), DefaultLimits())
	if err == nil {
		t.Fatal("expected lexical diagnostic")
	}
	diagnostic, ok := DiagnosticOf(err)
	if !ok || diagnostic.Code != CodeUnknownEscape || diagnostic.Phase != PhaseLexical || diagnostic.Origin == "" {
		t.Fatalf("diagnostic metadata = %#v", diagnostic)
	}
	quote := strings.IndexByte(source, '"')
	if diagnostic.PrimarySpan.Start.Offset != quote || diagnostic.PrimarySpan.End.Offset != quote+1 {
		t.Fatalf("lexical span = %#v, want opening quote point", diagnostic.PrimarySpan)
	}
}

func TestRootTruncationDiagnosticPreservesCauseAndPosition(t *testing.T) {
	err := newLayeredDiagnosticError([]byte("const x = 1;"), []resolverDiagnostic{
		{kind: resolver.DiagMalformed, phase: resolver.PhaseSyntax, message: "first", span: lexer.Span{Start: 0, End: 1}, pos: lexer.Position{Line: 1, Column: 1, Offset: 0}},
		{kind: resolver.DiagDiagnosticTruncated, phase: resolver.PhaseSyntax, message: "suppressed", span: lexer.Span{Start: 10, End: 10}, pos: lexer.Position{Line: 1, Column: 11, Offset: 10}, code: CodeDiagnosticTruncated},
	})
	diagnostics := Diagnostics(err)
	if len(diagnostics) != 2 || !diagnostics[1].IsTruncation() || diagnostics[1].PrimarySpan.Start.Offset != 10 {
		t.Fatalf("diagnostics = %#v", diagnostics)
	}
	if !errors.Is(err, ErrDiagnosticLimit) {
		t.Fatal("truncation cause was not preserved through layered diagnostics")
	}
}

func TestLayeredDiagnosticsPreserveDiscoveryOrderAndSelectPrimarySeparately(t *testing.T) {
	err := newLayeredDiagnosticError([]byte("bad input"), []resolverDiagnostic{
		{kind: resolver.DiagMalformed, phase: resolver.PhaseSyntax, message: "expected declaration", span: lexer.Span{Start: 0, End: 1}},
		{kind: resolver.DiagMalformed, phase: resolver.PhaseSyntax, message: "byte order mark is not allowed", span: lexer.Span{Start: 4, End: 5}},
	})
	diagnostics := Diagnostics(err)
	if len(diagnostics) != 2 || diagnostics[0].PrimarySpan.Start.Offset != 0 || diagnostics[1].PrimarySpan.Start.Offset != 4 {
		t.Fatalf("diagnostic order = %#v, want discovery order", diagnostics)
	}
	primary, ok := DiagnosticOf(err)
	if !ok || primary.PrimarySpan.Start.Offset != 4 {
		t.Fatalf("primary diagnostic = %#v, want preferred primary without reordering", primary)
	}
}

func TestRootNumericDiagnosticUsesOriginalLexemeSpan(t *testing.T) {
	source := "const x: uint8 = 256;"
	_, err := Parse([]byte(source))
	if err == nil {
		t.Fatal("expected numeric range diagnostic")
	}
	diagnostic, ok := DiagnosticOf(err)
	if !ok || diagnostic.Code != CodeNumericRange || diagnostic.Phase != PhaseValidation || !errors.Is(err, ErrNumericRange) {
		t.Fatalf("diagnostic = %#v, err=%v", diagnostic, err)
	}
	start := strings.Index(source, "256")
	if diagnostic.PrimarySpan.Start.Offset != start || diagnostic.PrimarySpan.End.Offset != start+3 {
		t.Fatalf("numeric span = %#v, want %d:%d", diagnostic.PrimarySpan, start, start+3)
	}
}
