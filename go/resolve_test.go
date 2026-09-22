package tlps

import (
	"reflect"
	"strings"
	"testing"

	"github.com/nathansandev/tlps/go/lexer"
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
