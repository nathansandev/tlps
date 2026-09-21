package resolver

import (
	"errors"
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
	result, err := resolveSource(t, "enum Mode: string { dev = \"dev\"; prod = \"prod\"; }\nstruct Node { value: int8; next: optional<Node>; }\nconst mode: Mode = \"dev\";\nconst number: int8 = 127;")
	if err != nil { t.Fatalf("Resolve: %v", err) }
	if result.Values["mode"].EnumName != "Mode" || result.Values["mode"].EnumMember != "dev" { t.Fatalf("enum metadata: %+v", result.Values["mode"]) }
	if result.Values["number"].RawNumber != "127" { t.Fatalf("raw number lost: %+v", result.Values["number"]) }
	if _, err := resolveSource(t, "const tooLarge: uint8 = 256;"); err == nil { t.Fatal("expected numeric range error") }
	if _, err := resolveSource(t, "struct Bad { next: Bad; }"); err == nil { t.Fatal("expected unguarded recursion error") }
}

func TestResolveUnionAndDiscriminatorMetadata(t *testing.T) {
	result, err := resolveSource(t, "struct Left { value: string; }\nstruct Right { value: int32; }\ntype Choice = Left | Right;\nconst choice: Choice = Left{value = \"ok\"};")
	if err != nil { t.Fatalf("Resolve: %v", err) }
	choice := result.Values["choice"]
	if choice.UnionBranch != "struct:Left" || len(choice.UnionPath) != 1 { t.Fatalf("union metadata: %+v", choice) }
	if _, err := resolveSource(t, "type Bad = map<string> | map<number>;\nconst x: Bad = {a: \"v\"};"); err == nil { t.Fatal("expected invalid unnamed discriminator union") }
}
