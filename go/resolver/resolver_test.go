package resolver

import (
	"errors"
	"strings"
	"testing"

	"github.com/nathansandev/tlps/go/ast"
	"github.com/nathansandev/tlps/go/lexer"
	"github.com/nathansandev/tlps/go/parser"
)

func resolveSource(t *testing.T, source string) (*Result, error) {
	t.Helper()
	doc, err := ast.Build(parser.ParseString(source))
	if err != nil { t.Fatalf("Build: %v", err) }
	return Resolve(doc, DefaultLimits())
}

func TestResolveOrderedDeclarationsAndDefault(t *testing.T) {
	result, err := resolveSource(t, "type Text = string;\nstruct Point { x: int32 = 0; y = 1 }\nconst label: Text = \"ready\";\nconst p = Point{x = 2};\ndefault p;")
	if err != nil { t.Fatalf("Resolve: %v", err) }
	if len(result.Declarations) != 5 || result.Names[0] != "label" || result.DefaultName != "p" { t.Fatalf("unexpected declarations: %+v", result) }
	if result.Values["p"] == nil || result.Values["p"].StructName != "Point" { t.Fatalf("struct value missing: %+v", result.Values["p"]) }
	if len(result.Values["p"].DefaultFields) != 1 || result.Values["p"].SuppliedFields["x"] != true { t.Fatalf("default/supplied metadata missing: %+v", result.Values["p"]) }
	if result.Values["p"].RawNumber != "" { t.Fatalf("root struct unexpectedly numeric: %+v", result.Values["p"]) }
}

func TestResolveBackwardReferencesAndInference(t *testing.T) {
	if _, err := resolveSource(t, "const first = later;\nconst later = 1;"); err == nil { t.Fatal("expected forward reference error") }
	result, err := resolveSource(t, "const values = [1, 2, 3];\nconst mixed = [1, \"two\"];\nconst object = {a: 1, b: 2};")
	if err != nil { t.Fatalf("Resolve: %v", err) }
	if result.Values["values"].Type.Kind != TypeArray || result.Values["values"].Type.Args[0].Kind != TypeNumber { t.Fatalf("array inference: %+v", result.Values["values"].Type) }
	if !result.Values["mixed"].Type.Mixed || result.Values["mixed"].Type.Args[0].Kind != TypeAny { t.Fatalf("mixed inference: %+v", result.Values["mixed"].Type) }
	if result.Values["object"].Type.Kind != TypeMap { t.Fatalf("map inference: %+v", result.Values["object"].Type) }
	if _, err := resolveSource(t, "const empty = [];\n"); err == nil { t.Fatal("expected empty inference error") }
}

func TestResolveReferenceDeepCopyMetadata(t *testing.T) {
	result, err := resolveSource(t, "const base = {nested: [1]};\nconst copy = base;")
	if err != nil { t.Fatalf("Resolve: %v", err) }
	base, copy := result.Values["base"], result.Values["copy"]
	if copy.Reference != "base" || copy.ReferenceTarget != base || copy == base { t.Fatalf("reference metadata/copy: copy=%+v base=%p", copy, base) }
	if copy.Entries[0].Value == base.Entries[0].Value { t.Fatal("reference child was not deep-copied") }
}

func TestResolveUnknownNamesAndMalformedASTProvenance(t *testing.T) {
	if _, err := resolveSource(t, "const value = MissingStruct{x = 1};"); err == nil { t.Fatal("expected unknown struct error") }
	doc := &ast.Document{Source: []byte("const x = ;"), HasErrors: true, Diagnostics: []ast.Diagnostic{{Span: lexer.Span{Start: 10, End: 11}, Message: "missing value"}}}
	result, err := Resolve(doc, DefaultLimits())
	if err == nil || result == nil || len(result.Diagnostics) != 1 { t.Fatalf("malformed provenance: result=%+v err=%v", result, err) }
	var diagnostics *DiagnosticsError
	if !errors.As(err, &diagnostics) || diagnostics.Diagnostics[0].Span.Start != 10 || diagnostics.Diagnostics[0].Phase != PhaseSyntax { t.Fatalf("diagnostic mapping: %#v", err) }
}

func TestResolveEnumsNumbersAndRecursion(t *testing.T) {
	// Builtin type names cannot be top-level const names (spec: lexical
	// structure / reserved names). Use a non-reserved identifier for the
	// successful raw-number path.
	result, err := resolveSource(t, "enum Mode: string { dev = \"dev\"; prod = \"prod\"; }\nstruct Node { value: int8; next: optional<Node>; }\nconst mode: Mode = \"dev\";\nconst n: int8 = 127;")
	if err != nil { t.Fatalf("Resolve: %v", err) }
	if result.Values["mode"].EnumName != "Mode" || result.Values["mode"].EnumMember != "dev" { t.Fatalf("enum metadata: %+v", result.Values["mode"]) }
	if result.Values["n"].RawNumber != "127" { t.Fatalf("raw number lost: %+v", result.Values["n"]) }
	if _, err := resolveSource(t, "const tooLarge: uint8 = 256;"); err == nil { t.Fatal("expected numeric range error") }
	if _, err := resolveSource(t, "struct Bad { next: Bad; }"); err == nil { t.Fatal("expected unguarded recursion error") }
	if _, err := resolveSource(t, "const number: int8 = 1;"); err == nil {
		t.Fatal("expected built-in type name conflict for const number")
	}
}

func TestResolveUnionAndDiscriminatorMetadata(t *testing.T) {
	// Distinct named struct branches must select exactly one branch without
	// retaining diagnostics from rejected candidates.
	result, err := resolveSource(t, "struct Left { value: string; }\nstruct Right { value: int32; }\ntype Choice = Left | Right;\nconst choice: Choice = Left{value = \"ok\"};")
	if err != nil { t.Fatalf("Resolve: %v", err) }
	choice := result.Values["choice"]
	if choice.UnionBranch != "struct:Left" || len(choice.UnionPath) != 1 { t.Fatalf("union metadata: %+v", choice) }
	if choice.StructName != "Left" || choice.DynamicType == nil || choice.DynamicType.Identity != "struct:Left" {
		t.Fatalf("union dynamic branch: %+v", choice)
	}
	if len(result.Diagnostics) != 0 {
		t.Fatalf("successful union selection left diagnostics: %+v", result.Diagnostics)
	}
	if _, err := resolveSource(t, "type Bad = map<string> | map<number>;\nconst x: Bad = {a: \"v\"};"); err == nil { t.Fatal("expected invalid unnamed discriminator union") }
	if _, err := resolveSource(t, "struct Left { value: string; }\nstruct Right { value: int32; }\ntype Choice = Left | Right;\nconst choice: Choice = Right{value = \"no\"};"); err == nil {
		t.Fatal("expected union branch type mismatch")
	}
}

func firstDiagnostic(t *testing.T, err error) Diagnostic {
	t.Helper()
	var diagnostics *DiagnosticsError
	if !errors.As(err, &diagnostics) || diagnostics == nil || len(diagnostics.Diagnostics) == 0 {
		t.Fatalf("expected DiagnosticsError, got %v", err)
	}
	return diagnostics.Diagnostics[0]
}

func TestResolveNestedDiagnosticSpans(t *testing.T) {
	// Nested non-string type-mismatch is attributed to the parent container
	// opening delimiter (shared type-mismatch fixture: offset of '[').
	const typeMismatchSrc = "const x: array<string> = [1];"
	_, err := resolveSource(t, typeMismatchSrc)
	if err == nil {
		t.Fatal("expected nested array type-mismatch")
	}
	d := firstDiagnostic(t, err)
	if d.Kind != DiagTypeMismatch {
		t.Fatalf("kind = %q, want %q", d.Kind, DiagTypeMismatch)
	}
	bracket := strings.IndexByte(typeMismatchSrc, '[')
	if d.Span.Start != bracket || d.Pos.Offset != bracket {
		t.Fatalf("type-mismatch span/pos = %+v/%+v, want container '[' at %d", d.Span, d.Pos, bracket)
	}

	// Nested numeric overflow must keep the number lexeme span so root numeric
	// position adjustment is not applied to an inappropriate parent delimiter.
	const numericSrc = "const x: array<uint8> = [256];"
	_, err = resolveSource(t, numericSrc)
	if err == nil {
		t.Fatal("expected nested numeric-range")
	}
	d = firstDiagnostic(t, err)
	if d.Kind != DiagNumericRange {
		t.Fatalf("kind = %q, want %q", d.Kind, DiagNumericRange)
	}
	numberStart := strings.IndexByte(numericSrc, '2')
	if d.Span.Start != numberStart || d.Pos.Offset != numberStart {
		t.Fatalf("numeric-range span/pos = %+v/%+v, want number at %d", d.Span, d.Pos, numberStart)
	}

	// Nested unknown field must keep the offending field name span, not the
	// enclosing array/map container.
	const unknownFieldSrc = "struct Point { x: int32; }\nconst pts: array<Point> = [Point{y = 1}];"
	_, err = resolveSource(t, unknownFieldSrc)
	if err == nil {
		t.Fatal("expected nested unknown-field")
	}
	d = firstDiagnostic(t, err)
	if d.Kind != DiagUnknownField {
		t.Fatalf("kind = %q, want %q", d.Kind, DiagUnknownField)
	}
	fieldStart := strings.LastIndexByte(unknownFieldSrc, 'y')
	if d.Span.Start != fieldStart || d.Pos.Offset != fieldStart {
		t.Fatalf("unknown-field span/pos = %+v/%+v, want field 'y' at %d", d.Span, d.Pos, fieldStart)
	}

	// Nested unknown reference must keep the reference identifier span.
	const unknownRefSrc = "const x: array<int32> = [missing];"
	_, err = resolveSource(t, unknownRefSrc)
	if err == nil {
		t.Fatal("expected nested unknown-name reference")
	}
	d = firstDiagnostic(t, err)
	if d.Kind != DiagUnknownName {
		t.Fatalf("kind = %q, want %q", d.Kind, DiagUnknownName)
	}
	refStart := strings.Index(unknownRefSrc, "missing")
	if d.Span.Start != refStart || d.Pos.Offset != refStart {
		t.Fatalf("unknown-name span/pos = %+v/%+v, want reference at %d", d.Span, d.Pos, refStart)
	}
}

func TestResolveArrayIndexDiagnosticPath(t *testing.T) {
	// Resolver keeps const-relative paths; document publication adds /values/.
	const src = `const values: array<int32> = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, "bad"];`
	_, err := resolveSource(t, src)
	if err == nil {
		t.Fatal("expected array element type-mismatch")
	}
	d := firstDiagnostic(t, err)
	if d.Kind != DiagTypeMismatch {
		t.Fatalf("kind = %q, want %q", d.Kind, DiagTypeMismatch)
	}
	if d.Path != "values/10" {
		t.Fatalf("path = %q, want %q", d.Path, "values/10")
	}
	// Shared fixture points at the first content byte inside the quotes, not
	// the opening quote and not the array '['.
	content := strings.Index(src, `"bad"`) + 1
	if d.Span.Start != content || d.Pos.Offset != content {
		t.Fatalf("array-index span/pos = %+v/%+v, want string content at %d", d.Span, d.Pos, content)
	}

	// Unrelated nested field paths stay const-relative without a duplicated
	// /values root segment.
	const fieldSrc = "struct Point { x: int32; }\nconst pts: array<Point> = [Point{y = 1}];"
	_, err = resolveSource(t, fieldSrc)
	if err == nil {
		t.Fatal("expected nested unknown-field")
	}
	d = firstDiagnostic(t, err)
	if d.Kind != DiagUnknownField {
		t.Fatalf("kind = %q, want %q", d.Kind, DiagUnknownField)
	}
	if d.Path != "pts/0/y" {
		t.Fatalf("field path = %q, want %q", d.Path, "pts/0/y")
	}
	fieldStart := strings.LastIndexByte(fieldSrc, 'y')
	if d.Span.Start != fieldStart || d.Pos.Offset != fieldStart {
		t.Fatalf("unknown-field span/pos = %+v/%+v, want field 'y' at %d", d.Span, d.Pos, fieldStart)
	}
}

func TestResolveDiagnosticCapAddsOneDeterministicTruncationRecord(t *testing.T) {
	doc := &ast.Document{
		Source:    []byte("bad input"),
		HasErrors: true,
		Diagnostics: []ast.Diagnostic{
			{Span: lexer.Span{Start: 0, End: 1}, Message: "first syntax error", Code: "TLPS2001", Phase: "syntax", Origin: "parser"},
			{Span: lexer.Span{Start: 4, End: 5}, Message: "second syntax error", Code: "TLPS2001", Phase: "syntax", Origin: "parser"},
		},
	}
	limits := DefaultLimits()
	limits.MaxDiagnostics = 1
	result, err := Resolve(doc, limits)
	if err == nil || result == nil {
		t.Fatalf("Resolve result=%#v err=%v, want capped diagnostics", result, err)
	}
	if len(result.Diagnostics) != 2 {
		t.Fatalf("diagnostic count = %d, want retained cap plus truncation", len(result.Diagnostics))
	}
	truncated := result.Diagnostics[1]
	if truncated.Kind != DiagDiagnosticTruncated || truncated.Code != "TLPS9001" || truncated.Phase != PhaseSyntax || truncated.Span.Start != 4 || truncated.Span.End != 5 {
		t.Fatalf("truncation diagnostic = %#v", truncated)
	}
}
