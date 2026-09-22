package ast

import (
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"

	"github.com/nathansandev/tlps/go/parser"
)

func buildString(t *testing.T, src string) *Document {
	t.Helper()
	doc, err := Build(parser.ParseString(src))
	if err != nil {
		t.Fatalf("Build: %v", err)
	}
	if doc == nil {
		t.Fatalf("Build returned nil document")
	}
	return doc
}

func TestBuildNilTree(t *testing.T) {
	if _, err := Build(nil); err == nil {
		t.Fatalf("expected error for nil tree")
	}
	if _, err := Build(&parser.Tree{}); err == nil {
		t.Fatalf("expected error for nil root")
	}
	bad := &parser.Tree{Root: &parser.Node{Kind: parser.KindConstDecl}}
	if _, err := Build(bad); err == nil {
		t.Fatalf("expected error for non-document root")
	}
}

func TestBuildOrderedDeclarations(t *testing.T) {
	src := "" +
		"type Text = string;\n" +
		"struct Point { x: int32 = 0; y = 1 };\n" +
		"enum Mode: string { dev = \"dev\"; prod = \"prod\"; }\n" +
		"const label: Text = \"ready\";\n" +
		"const p = Point{x = 1, y = 2};\n" +
		"default label;\n"
	doc := buildString(t, src)
	if len(doc.Declarations) != 6 {
		t.Fatalf("decls=%d want 6", len(doc.Declarations))
	}
	want := []DeclKind{DeclType, DeclStruct, DeclEnum, DeclConst, DeclConst, DeclDefault}
	names := []string{"Text", "Point", "Mode", "label", "p", "label"}
	for i, d := range doc.Declarations {
		if d.Kind != want[i] {
			t.Fatalf("decl[%d].Kind=%s want %s", i, d.Kind, want[i])
		}
		if d.Name != names[i] {
			t.Fatalf("decl[%d].Name=%q want %q", i, d.Name, names[i])
		}
		if d.NameSpan.Empty() && d.Name != "" {
			t.Fatalf("decl[%d] missing name span", i)
		}
		if d.Span.Empty() {
			t.Fatalf("decl[%d] missing span", i)
		}
	}

	if doc.Declarations[0].Alias == nil || doc.Declarations[0].Alias.Kind != TypeName || doc.Declarations[0].Alias.Name != "string" {
		t.Fatalf("type alias: %+v", doc.Declarations[0].Alias)
	}

	st := doc.Declarations[1]
	if len(st.Fields) != 2 {
		t.Fatalf("struct fields=%d want 2", len(st.Fields))
	}
	if st.Fields[0].Name != "x" || !st.Fields[0].HasExplicitType || st.Fields[0].Type == nil || st.Fields[0].Type.Name != "int32" {
		t.Fatalf("field x: %+v", st.Fields[0])
	}
	if st.Fields[0].Default == nil || st.Fields[0].Default.Kind != ValueNumber || st.Fields[0].Default.Raw != "0" {
		t.Fatalf("field x default: %+v", st.Fields[0].Default)
	}
	if st.Fields[1].Name != "y" || st.Fields[1].HasExplicitType || st.Fields[1].Default == nil || st.Fields[1].Default.Raw != "1" {
		t.Fatalf("field y: %+v", st.Fields[1])
	}

	en := doc.Declarations[2]
	if en.EnumBase == nil || en.EnumBase.Name != "string" {
		t.Fatalf("enum base: %+v", en.EnumBase)
	}
	if len(en.EnumMembers) != 2 || en.EnumMembers[0].Name != "dev" || en.EnumMembers[1].Name != "prod" {
		t.Fatalf("enum members: %+v", en.EnumMembers)
	}
	if en.EnumMembers[0].Value == nil || en.EnumMembers[0].Value.Kind != ValueString || en.EnumMembers[0].Value.Cooked != "dev" {
		t.Fatalf("enum member value: %+v", en.EnumMembers[0].Value)
	}

	c := doc.Declarations[3]
	if !c.HasExplicitType || c.Type == nil || c.Type.Name != "Text" {
		t.Fatalf("typed const type: explicit=%v type=%+v", c.HasExplicitType, c.Type)
	}
	if c.Value == nil || c.Value.Kind != ValueString || c.Value.Cooked != "ready" {
		t.Fatalf("typed const value: %+v", c.Value)
	}

	def := doc.Declarations[5]
	if def.Kind != DeclDefault || def.Name != "label" || def.Value != nil {
		t.Fatalf("default: %+v", def)
	}
}

func TestBuildUnresolvedAndForwardNames(t *testing.T) {
	// Forward reference, unknown type, unknown struct name: all survive by spelling.
	src := "" +
		"const early = later;\n" +
		"const later = 1;\n" +
		"const typed: UnknownType = 2;\n" +
		"const inst = MissingStruct{x = 1};\n" +
		"const forced = AlsoMissing!{extra = true};\n" +
		"type Alias = ForwardName | array<NotYet>;\n" +
		"default missing_default;\n"
	doc := buildString(t, src)

	if len(doc.Declarations) != 7 {
		t.Fatalf("decls=%d want 7", len(doc.Declarations))
	}

	v := doc.Declarations[0].Value
	if v == nil || v.Kind != ValueRef || v.Name != "later" {
		t.Fatalf("forward ref: %+v", v)
	}

	ty := doc.Declarations[2].Type
	if ty == nil || ty.Kind != TypeName || ty.Name != "UnknownType" {
		t.Fatalf("unknown type: %+v", ty)
	}

	inst := doc.Declarations[3].Value
	if inst == nil || inst.Kind != ValueStruct || inst.StructName != "MissingStruct" || inst.Forced {
		t.Fatalf("undeclared struct inst: %+v", inst)
	}
	if len(inst.Entries) != 1 || inst.Entries[0].Key != "x" {
		t.Fatalf("struct entries: %+v", inst.Entries)
	}

	forced := doc.Declarations[4].Value
	if forced == nil || forced.Kind != ValueStruct || forced.StructName != "AlsoMissing" || !forced.Forced {
		t.Fatalf("forced undeclared: %+v", forced)
	}

	alias := doc.Declarations[5].Alias
	if alias == nil || alias.Kind != TypeUnion || len(alias.Branches) != 2 {
		t.Fatalf("union alias: %+v", alias)
	}
	if alias.Branches[0].Name != "ForwardName" {
		t.Fatalf("union branch0: %+v", alias.Branches[0])
	}
	ctor := alias.Branches[1]
	if ctor.Kind != TypeConstructor || ctor.Name != "array" || len(ctor.Args) != 1 || ctor.Args[0].Name != "NotYet" {
		t.Fatalf("constructor: %+v", ctor)
	}

	if doc.Declarations[6].Name != "missing_default" {
		t.Fatalf("default target: %q", doc.Declarations[6].Name)
	}

	if doc.HasErrors {
		for _, d := range doc.Diagnostics {
			t.Logf("diag: %s @ %d:%d", d.Message, d.Span.Start, d.Span.End)
		}
		t.Fatalf("unresolved names must not be builder errors; diags=%d", len(doc.Diagnostics))
	}
}

func TestBuildStructForcedAndStrictSyntax(t *testing.T) {
	src := "const a = Point{};\nconst b = Point!{};\nconst c = Point{x = 1, y = 2,};\nconst d = Undeclared!{k = \"v\"};\n"
	doc := buildString(t, src)
	if len(doc.Declarations) != 4 {
		t.Fatalf("decls=%d", len(doc.Declarations))
	}

	a := doc.Declarations[0].Value
	if a.Kind != ValueStruct || a.StructName != "Point" || a.Forced || len(a.Entries) != 0 {
		t.Fatalf("strict empty: %+v", a)
	}
	b := doc.Declarations[1].Value
	if b.Kind != ValueStruct || !b.Forced || b.StructName != "Point" {
		t.Fatalf("forced empty: %+v", b)
	}
	c := doc.Declarations[2].Value
	if c.Forced || len(c.Entries) != 2 || c.Entries[0].Kind != EntryStruct {
		t.Fatalf("strict entries: %+v", c)
	}
	if c.Entries[0].KeyQuoted || c.Entries[0].Key != "x" {
		t.Fatalf("entry key: %+v", c.Entries[0])
	}
	d := doc.Declarations[3].Value
	if d.Kind != ValueStruct || !d.Forced || d.StructName != "Undeclared" {
		t.Fatalf("undeclared forced: %+v", d)
	}
	if len(d.Entries) != 1 || d.Entries[0].Value == nil || d.Entries[0].Value.Cooked != "v" {
		t.Fatalf("forced entry value: %+v", d.Entries)
	}
}

func TestBuildValueKindsAndCompounds(t *testing.T) {
	src := "" +
		"const n = null;\n" +
		"const t = true;\n" +
		"const f = false;\n" +
		"const s = \"hi\";\n" +
		"const num = 42;\n" +
		"const r = n;\n" +
		"const arr = [1, true, null, \"x\",];\n" +
		"const obj = { a: 1, \"b\": 2, nested: { z: 3 } };\n"
	doc := buildString(t, src)
	if len(doc.Declarations) != 8 {
		t.Fatalf("decls=%d", len(doc.Declarations))
	}

	check := []struct {
		kind ValueKind
		test func(*Value) bool
	}{
		{ValueNull, func(v *Value) bool { return true }},
		{ValueBool, func(v *Value) bool { return v.Bool }},
		{ValueBool, func(v *Value) bool { return !v.Bool }},
		{ValueString, func(v *Value) bool { return v.Cooked == "hi" && v.Raw == `"hi"` }},
		{ValueNumber, func(v *Value) bool { return v.Raw == "42" }},
		{ValueRef, func(v *Value) bool { return v.Name == "n" }},
		{ValueArray, func(v *Value) bool {
			return len(v.Elements) == 4 &&
				v.Elements[0].Kind == ValueNumber &&
				v.Elements[1].Kind == ValueBool &&
				v.Elements[2].Kind == ValueNull &&
				v.Elements[3].Kind == ValueString
		}},
		{ValueObject, func(v *Value) bool {
			if len(v.Entries) != 3 {
				return false
			}
			if v.Entries[0].Key != "a" || v.Entries[0].KeyQuoted {
				return false
			}
			if v.Entries[1].Key != "b" || !v.Entries[1].KeyQuoted || v.Entries[1].KeyRaw != `"b"` {
				return false
			}
			nest := v.Entries[2].Value
			return nest != nil && nest.Kind == ValueObject && len(nest.Entries) == 1 && nest.Entries[0].Key == "z"
		}},
	}
	for i, c := range check {
		v := doc.Declarations[i].Value
		if v == nil || v.Kind != c.kind || !c.test(v) {
			t.Fatalf("value[%d]: kind=%v val=%+v", i, c.kind, v)
		}
		if v.Span.Empty() {
			t.Fatalf("value[%d] empty span", i)
		}
	}
}

func TestBuildQuotedKeysAndExplicitTypeFlags(t *testing.T) {
	src := "const x: map<string> = { regular: 1, \"default\": 2, \"lib-a\": 3 };\n" +
		"const y = 1;\n"
	doc := buildString(t, src)

	x := doc.Declarations[0]
	if !x.HasExplicitType {
		t.Fatalf("const x must have explicit type")
	}
	if x.Type == nil || x.Type.Kind != TypeConstructor || x.Type.Name != "map" {
		t.Fatalf("type: %+v", x.Type)
	}
	obj := x.Value
	if obj == nil || obj.Kind != ValueObject || len(obj.Entries) != 3 {
		t.Fatalf("object: %+v", obj)
	}
	if obj.Entries[0].KeyQuoted || obj.Entries[0].Key != "regular" {
		t.Fatalf("bare key: %+v", obj.Entries[0])
	}
	if !obj.Entries[1].KeyQuoted || obj.Entries[1].Key != "default" || obj.Entries[1].KeyCooked != "default" {
		t.Fatalf("quoted reserved key: %+v", obj.Entries[1])
	}
	if !obj.Entries[2].KeyQuoted || obj.Entries[2].Key != "lib-a" {
		t.Fatalf("quoted hyphen key: %+v", obj.Entries[2])
	}

	y := doc.Declarations[1]
	if y.HasExplicitType || y.Type != nil {
		t.Fatalf("const y must not have explicit type")
	}
}

func TestBuildRawAndCookedStrings(t *testing.T) {
	src := "const escaped = \"quote: \\\" slash \\\\ line\\n tab\\t snowman \\u263a\";\n" +
		"const plain = \"hello\";\n" +
		"const empty = \"\";\n"
	doc := buildString(t, src)

	esc := doc.Declarations[0].Value
	if esc.Kind != ValueString {
		t.Fatalf("kind=%s", esc.Kind)
	}
	if !strings.HasPrefix(esc.Raw, `"`) || !strings.HasSuffix(esc.Raw, `"`) {
		t.Fatalf("raw must keep quotes: %q", esc.Raw)
	}
	if !strings.Contains(esc.Raw, `\n`) || !strings.Contains(esc.Raw, `\u263a`) {
		t.Fatalf("raw lost escape spellings: %q", esc.Raw)
	}
	wantCooked := "quote: \" slash \\ line\n tab\t snowman ☺"
	if esc.Cooked != wantCooked {
		t.Fatalf("cooked=%q want %q", esc.Cooked, wantCooked)
	}
	if esc.CookErr != "" {
		t.Fatalf("unexpected cook err: %s", esc.CookErr)
	}

	if doc.Declarations[1].Value.Cooked != "hello" || doc.Declarations[1].Value.Raw != `"hello"` {
		t.Fatalf("plain: %+v", doc.Declarations[1].Value)
	}
	if doc.Declarations[2].Value.Cooked != "" || doc.Declarations[2].Value.Raw != `""` {
		t.Fatalf("empty: %+v", doc.Declarations[2].Value)
	}
}

func TestBuildStringCookErrors(t *testing.T) {
	cases := []struct {
		name    string
		src     string
		wantSub string
	}{
		{"unknown escape", `const s = "\q";`, "unknown escape"},
		{"truncated escape", "const s = \"\\", "truncated escape"},
		{"surrogate", `const s = "\uD800";`, "Unicode scalar"},
		{"unterminated", "const s = \"open", "unterminated"},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			doc := buildString(t, tc.src)
			if !doc.HasErrors {
				t.Fatalf("expected HasErrors")
			}
			var found bool
			for _, d := range doc.Declarations {
				if d.Kind != DeclConst || d.Value == nil {
					continue
				}
				v := d.Value
				if v.Kind == ValueString {
					found = true
					if v.Raw == "" {
						t.Fatalf("raw must be retained")
					}
					if v.CookErr == "" && !diagContains(doc, tc.wantSub) {
						t.Fatalf("cook err empty and no diag containing %q; diags=%v", tc.wantSub, doc.Diagnostics)
					}
					if v.CookErr != "" && !strings.Contains(v.CookErr, tc.wantSub) && !diagContains(doc, tc.wantSub) {
						t.Fatalf("cook=%q diags=%v want substring %q", v.CookErr, doc.Diagnostics, tc.wantSub)
					}
				}
			}
			if !found && !diagContains(doc, tc.wantSub) {
				if len(doc.Diagnostics) == 0 {
					t.Fatalf("expected string cook provenance; decls=%v diags=%v", declSummary(doc), doc.Diagnostics)
				}
			}
		})
	}
}

func TestBuildStringCookErrorSpansUseRawOffsets(t *testing.T) {
	src := `const value = "\u12xz";`
	doc := buildString(t, src)
	if len(doc.Declarations) != 1 || doc.Declarations[0].Value == nil {
		t.Fatalf("declarations=%#v", doc.Declarations)
	}
	value := doc.Declarations[0].Value
	if value.CookErr == "invalid numeric escape" && value.CookErrSpan.Start != strings.Index(src, "x") {
		t.Fatalf("cook error span=%#v want x offset %d", value.CookErrSpan, strings.Index(src, "x"))
	}
	if value.CookErr == "" {
		t.Fatalf("missing cook error")
	}
}

func TestBuildRawNumbersNoClassification(t *testing.T) {
	src := "" +
		"const a = 1_000.25e-2;\n" +
		"const b = 0xFF;\n" +
		"const c = 1__2;\n" +
		"const d = 999999999999999999999999999999;\n" +
		"const e = 1.2.3;\n"
	doc := buildString(t, src)

	a := doc.Declarations[0].Value
	if a == nil || a.Kind != ValueNumber || a.Raw != "1_000.25e-2" {
		t.Fatalf("a: %+v", a)
	}
	if a.Bool || a.Cooked != "" {
		t.Fatalf("number must not set bool/cooked: %+v", a)
	}

	for i, d := range doc.Declarations {
		if d.Kind != DeclConst || d.Value == nil {
			continue
		}
		v := d.Value
		// Greedy number lexemes stay ValueNumber with raw text only.
		if v.Kind == ValueNumber && v.Raw == "" {
			t.Fatalf("number[%d] empty raw", i)
		}
		if i >= 1 && v.Kind == ValueNumber {
			// Invalid forms are still raw numbers; no range classification.
			if v.Cooked != "" || v.Bool {
				t.Fatalf("number[%d] classified: %+v", i, v)
			}
		}
	}
}

func TestBuildSpansAndSourceOrder(t *testing.T) {
	src := "const a = 1;\nconst b = 2;\nconst c = {k: 3};\n"
	doc := buildString(t, src)
	if string(doc.Source) != src {
		t.Fatalf("source not retained")
	}

	for i, d := range doc.Declarations {
		if i > 0 && d.Span.Start < doc.Declarations[i-1].Span.Start {
			t.Fatalf("declaration order/spans not monotonic: %v then %v", doc.Declarations[i-1].Span, d.Span)
		}
		if d.NameSpan.Start < d.Span.Start || d.NameSpan.End > d.Span.End {
			t.Fatalf("name span outside decl span: name=%v decl=%v", d.NameSpan, d.Span)
		}
		if d.Value != nil {
			if d.Value.Span.Start < d.Span.Start || d.Value.Span.End > d.Span.End {
				t.Fatalf("value span outside decl: val=%v decl=%v", d.Value.Span, d.Span)
			}
		}
	}

	obj := doc.Declarations[2].Value
	if obj.Kind != ValueObject || len(obj.Entries) != 1 {
		t.Fatalf("object: %+v", obj)
	}
	e := obj.Entries[0]
	if e.KeySpan.Empty() || e.Value == nil || e.Value.Span.Empty() {
		t.Fatalf("entry spans: %+v", e)
	}
	if e.KeySpan.Start < e.Span.Start || e.Value.Span.End > e.Span.End {
		t.Fatalf("entry child spans: entry=%v key=%v val=%v", e.Span, e.KeySpan, e.Value.Span)
	}
}

func TestBuildErrorProvenanceAndMalformedTermination(t *testing.T) {
	cases := []string{
		`const`,
		`const x =`,
		`const x = {`,
		`const x = [1, 2`,
		`const x = Point{x = `,
		`struct S { a: `,
		`enum E: string { a = }`,
		`const x = {a: 1 b: 2}`,
		`@@@@`,
		`const x = 1; ;;;`,
		"a\x00b",
		"\xef\xbb\xbfconst x = 1",
		`const const = 1`,
		`{{{{`,
	}
	for _, src := range cases {
		t.Run(shortName(src), func(t *testing.T) {
			tree := parser.ParseString(src)
			doc, err := Build(tree)
			if err != nil {
				t.Fatalf("Build must terminate without hard error: %v", err)
			}
			if doc == nil {
				t.Fatalf("nil document")
			}
			if !doc.HasErrors && !tree.HasErrors() {
				t.Fatalf("expected errors for %q", src)
			}
			if tree.HasErrors() && !doc.HasErrors {
				t.Fatalf("CST errors must surface as document HasErrors")
			}
			if len(doc.Declarations) > len(src)+8 {
				t.Fatalf("declaration count %d not proportional to input len %d", len(doc.Declarations), len(src))
			}
			for _, d := range doc.Diagnostics {
				if d.Message == "" {
					t.Fatalf("empty diagnostic message")
				}
			}
		})
	}
}

func TestBuildMissingValueProvenance(t *testing.T) {
	doc := buildString(t, `const x = ;`)
	if !doc.HasErrors {
		t.Fatalf("expected errors")
	}
	if len(doc.Declarations) != 1 {
		t.Fatalf("decls=%d", len(doc.Declarations))
	}
	v := doc.Declarations[0].Value
	if v == nil || v.Kind != ValueError {
		t.Fatalf("missing value must be ValueError, got %+v", v)
	}
	if v.Err == "" {
		t.Fatalf("error value needs provenance message")
	}
}

func TestBuildParserDiagnosticsMirrored(t *testing.T) {
	doc := buildString(t, `const x = {a: 1 b: 2}`)
	if !doc.HasErrors {
		t.Fatalf("expected errors")
	}
	if len(doc.Diagnostics) == 0 {
		t.Fatalf("parser diagnostics must be mirrored onto Document")
	}
	v := doc.Declarations[0].Value
	if v == nil || v.Kind != ValueObject {
		t.Fatalf("recoverable object: %+v", v)
	}
	if len(v.Entries) < 2 {
		t.Fatalf("expected both entries retained, got %d", len(v.Entries))
	}
}

func TestBuildDiagnosticLimitRetainsOneTruncationRecord(t *testing.T) {
	tree := parser.ParseString(`const first = ; const second = ;`)
	doc, err := BuildWithDiagnosticLimit(tree, 1)
	if err != nil {
		t.Fatalf("BuildWithDiagnosticLimit: %v", err)
	}
	if len(doc.Diagnostics) != 2 {
		t.Fatalf("diagnostics = %d, want retained cap plus truncation", len(doc.Diagnostics))
	}
	truncations := 0
	for _, diagnostic := range doc.Diagnostics {
		if diagnostic.Code == "TLPS9001" {
			truncations++
		}
	}
	if truncations != 1 || doc.Diagnostics[1].Message != "diagnostic limit reached; further diagnostics suppressed" {
		t.Fatalf("diagnostics = %#v, want one deterministic truncation record", doc.Diagnostics)
	}
}

func TestBuildTypeConstructorsAndUnions(t *testing.T) {
	src := "const a: array<uint16> = [];\n" +
		"const b: map<string> = {};\n" +
		"const c: tuple<string, number,> = [\"a\", 1];\n" +
		"const d: optional<int32> = null;\n" +
		"type U = string | int8 | array<bool>;\n"
	doc := buildString(t, src)

	checks := []struct {
		name string
		kind TypeKind
		args int
	}{
		{"array", TypeConstructor, 1},
		{"map", TypeConstructor, 1},
		{"tuple", TypeConstructor, 2},
		{"optional", TypeConstructor, 1},
	}
	for i, c := range checks {
		ty := doc.Declarations[i].Type
		if ty == nil || ty.Kind != c.kind || ty.Name != c.name || len(ty.Args) != c.args {
			t.Fatalf("type[%d]: %+v want %s args=%d", i, ty, c.name, c.args)
		}
	}
	u := doc.Declarations[4].Alias
	if u == nil || u.Kind != TypeUnion || len(u.Branches) != 3 {
		t.Fatalf("union: %+v", u)
	}
	if u.Branches[0].Name != "string" || u.Branches[2].Kind != TypeConstructor {
		t.Fatalf("union branches: %+v", u.Branches)
	}
}

func TestBuildDirectReferenceSyntax(t *testing.T) {
	src := "const a = 1; const b = a; const c = [a, b]; const d = {k: a};\n"
	doc := buildString(t, src)
	ref := doc.Declarations[1].Value
	if ref.Kind != ValueRef || ref.Name != "a" || ref.NameSpan.Empty() {
		t.Fatalf("direct ref: %+v", ref)
	}
	arr := doc.Declarations[2].Value
	if arr.Elements[0].Kind != ValueRef || arr.Elements[0].Name != "a" {
		t.Fatalf("array ref: %+v", arr.Elements[0])
	}
	obj := doc.Declarations[3].Value
	if obj.Entries[0].Value.Kind != ValueRef || obj.Entries[0].Value.Name != "a" {
		t.Fatalf("object ref: %+v", obj.Entries[0].Value)
	}
}

func TestBuildEmptyAndCommentsOnly(t *testing.T) {
	for _, src := range []string{"", "// only\n/* block */\n", "\n\n"} {
		doc := buildString(t, src)
		if len(doc.Declarations) != 0 {
			t.Fatalf("src=%q decls=%v", src, declSummary(doc))
		}
		if doc.HasErrors {
			t.Fatalf("src=%q unexpected errors: %v", src, doc.Diagnostics)
		}
	}
}

func TestBuildRepresentativeFixtures(t *testing.T) {
	dir := specValidDir(t)
	entries, err := os.ReadDir(dir)
	if err != nil {
		t.Fatalf("readdir: %v", err)
	}
	var count int
	for _, e := range entries {
		if e.IsDir() || !strings.HasSuffix(e.Name(), ".tlps") {
			continue
		}
		count++
		name := e.Name()
		t.Run(name, func(t *testing.T) {
			data, err := os.ReadFile(filepath.Join(dir, name))
			if err != nil {
				t.Fatalf("read: %v", err)
			}
			tree := parser.Parse(data)
			doc, err := Build(tree)
			if err != nil {
				t.Fatalf("Build: %v", err)
			}
			if string(doc.Source) != string(data) {
				t.Fatalf("source bytes not retained")
			}
			if tree.HasErrors() {
				t.Fatalf("valid fixture CST has errors: %v\n%s", tree.Diagnostics, name)
			}
			if doc.HasErrors {
				t.Fatalf("valid fixture AST HasErrors: %v", doc.Diagnostics)
			}
			for i, d := range doc.Declarations {
				if d.Kind == DeclError {
					t.Fatalf("unexpected error decl[%d] in valid fixture: %s", i, d.Err)
				}
				if d.Name == "" && d.Kind != DeclError {
					t.Fatalf("decl[%d] missing name kind=%s", i, d.Kind)
				}
				if d.Span.Empty() && len(data) > 0 {
					t.Fatalf("decl[%d] %s %q empty span", i, d.Kind, d.Name)
				}
				assertDeclLowered(t, d)
			}
		})
	}
	if count == 0 {
		t.Fatalf("no valid fixtures found under %s", dir)
	}
}

func TestBuildStructInstantiationFixture(t *testing.T) {
	data, err := os.ReadFile(filepath.Join(specValidDir(t), "struct-instantiations.tlps"))
	if err != nil {
		t.Fatalf("read: %v", err)
	}
	doc := buildString(t, string(data))
	var structs int
	var sawEmpty, sawFull bool
	for _, d := range doc.Declarations {
		if d.Kind == DeclStruct && d.Name == "Point" {
			if len(d.Fields) != 2 {
				t.Fatalf("Point fields=%d", len(d.Fields))
			}
		}
		if d.Kind == DeclConst && d.Value != nil && d.Value.Kind == ValueStruct {
			structs++
			if d.Name == "empty" {
				sawEmpty = true
				if d.Value.Forced || len(d.Value.Entries) != 0 || d.Value.StructName != "Point" {
					t.Fatalf("empty: %+v", d.Value)
				}
			}
			if d.Name == "full" {
				sawFull = true
				if len(d.Value.Entries) != 2 {
					t.Fatalf("full entries: %+v", d.Value.Entries)
				}
			}
		}
		if d.Kind == DeclConst && d.Value != nil && d.Value.Kind == ValueArray {
			for _, el := range d.Value.Elements {
				if el.Kind == ValueStruct {
					structs++
				}
			}
		}
		if d.Kind == DeclConst && d.Value != nil && d.Value.Kind == ValueObject {
			for _, e := range d.Value.Entries {
				if e.Value != nil && e.Value.Kind == ValueStruct {
					structs++
				}
			}
		}
	}
	if !sawEmpty || !sawFull {
		t.Fatalf("missing empty/full consts")
	}
	if structs < 5 {
		t.Fatalf("struct instantiations=%d want at least 5", structs)
	}
}

func TestBuilderReuse(t *testing.T) {
	b := NewBuilder()
	d1, err := b.Build(parser.ParseString(`const a = 1;`))
	if err != nil || len(d1.Declarations) != 1 || d1.Declarations[0].Name != "a" {
		t.Fatalf("first build: %v %+v", err, d1)
	}
	d2, err := b.Build(parser.ParseString(`const b = 2; const c = 3;`))
	if err != nil || len(d2.Declarations) != 2 {
		t.Fatalf("second build: %v %+v", err, d2)
	}
	if d2.Declarations[0].Name != "b" {
		t.Fatalf("builder state leaked: %q", d2.Declarations[0].Name)
	}
}

func TestBuildNoRootPackageImport(t *testing.T) {
	// The ast package must not import the root tlps package (cycle / layering).
	_, file, _, ok := runtime.Caller(0)
	if !ok {
		t.Fatalf("runtime.Caller failed")
	}
	dir := filepath.Dir(file)
	entries, err := os.ReadDir(dir)
	if err != nil {
		t.Fatalf("readdir: %v", err)
	}
	for _, e := range entries {
		name := e.Name()
		if e.IsDir() || !strings.HasSuffix(name, ".go") || strings.HasSuffix(name, "_test.go") {
			continue
		}
		data, err := os.ReadFile(filepath.Join(dir, name))
		if err != nil {
			t.Fatalf("read %s: %v", name, err)
		}
		for _, line := range strings.Split(string(data), "\n") {
			trim := strings.TrimSpace(line)
			if trim == `"github.com/nathansandev/tlps/go"` {
				t.Fatalf("%s imports root tlps package", name)
			}
		}
	}
}

// --- helpers ---

func assertDeclLowered(t *testing.T, d *Declaration) {
	t.Helper()
	switch d.Kind {
	case DeclConst:
		if d.Value == nil {
			t.Fatalf("const %q missing value", d.Name)
		}
		assertValue(t, d.Value)
		if d.HasExplicitType {
			if d.Type == nil {
				t.Fatalf("const %q explicit type flag without type", d.Name)
			}
			assertType(t, d.Type)
		}
	case DeclStruct:
		for _, f := range d.Fields {
			if f.Name == "" {
				t.Fatalf("struct field missing name")
			}
			if f.HasExplicitType && f.Type != nil {
				assertType(t, f.Type)
			}
			if f.Default != nil {
				assertValue(t, f.Default)
			}
		}
	case DeclType:
		if d.Alias == nil {
			t.Fatalf("type %q missing alias", d.Name)
		}
		assertType(t, d.Alias)
	case DeclEnum:
		if d.EnumBase != nil {
			assertType(t, d.EnumBase)
		}
		for _, m := range d.EnumMembers {
			if m.Name == "" || m.Value == nil {
				t.Fatalf("enum member incomplete: %+v", m)
			}
			assertValue(t, m.Value)
		}
	case DeclDefault:
		// name only
	}
}

func assertType(t *testing.T, ty *TypeExpr) {
	t.Helper()
	if ty == nil {
		t.Fatalf("nil type")
	}
	switch ty.Kind {
	case TypeName:
		if ty.Name == "" {
			t.Fatalf("type name empty: %+v", ty)
		}
	case TypeConstructor:
		if ty.Name == "" {
			t.Fatalf("constructor name empty")
		}
		for _, a := range ty.Args {
			assertType(t, a)
		}
	case TypeUnion:
		if len(ty.Branches) < 2 {
			t.Fatalf("union needs branches: %+v", ty)
		}
		for _, b := range ty.Branches {
			assertType(t, b)
		}
	case TypeError:
		// allowed with Err
	default:
		t.Fatalf("unknown type kind %v", ty.Kind)
	}
}

func assertValue(t *testing.T, v *Value) {
	t.Helper()
	if v == nil {
		t.Fatalf("nil value")
	}
	switch v.Kind {
	case ValueNull, ValueBool:
		// ok
	case ValueString:
		if v.Raw == "" && v.CookErr == "" {
			t.Fatalf("string without raw: %+v", v)
		}
	case ValueNumber:
		if v.Raw == "" {
			t.Fatalf("number without raw")
		}
	case ValueRef:
		if v.Name == "" {
			t.Fatalf("ref without name")
		}
	case ValueArray:
		for _, el := range v.Elements {
			assertValue(t, el)
		}
	case ValueObject:
		for _, e := range v.Entries {
			if e.Kind == EntryError {
				continue
			}
			if e.Value != nil {
				assertValue(t, e.Value)
			}
		}
	case ValueStruct:
		if v.StructName == "" && v.Err == "" {
			t.Fatalf("struct without name: %+v", v)
		}
		for _, e := range v.Entries {
			if e.Value != nil {
				assertValue(t, e.Value)
			}
		}
	case ValueError:
		if v.Err == "" {
			t.Fatalf("error value without message")
		}
	default:
		t.Fatalf("unknown value kind %v", v.Kind)
	}
}

func diagContains(doc *Document, sub string) bool {
	for _, d := range doc.Diagnostics {
		if strings.Contains(d.Message, sub) {
			return true
		}
	}
	return false
}

func declSummary(doc *Document) []string {
	out := make([]string, 0, len(doc.Declarations))
	for _, d := range doc.Declarations {
		out = append(out, d.Kind.String()+":"+d.Name)
	}
	return out
}

func shortName(src string) string {
	s := strings.ReplaceAll(src, "\n", "\\n")
	s = strings.ReplaceAll(s, "\r", "\\r")
	if len(s) > 40 {
		s = s[:40] + "..."
	}
	if s == "" {
		return "empty"
	}
	return s
}

func specValidDir(t *testing.T) string {
	t.Helper()
	_, file, _, ok := runtime.Caller(0)
	if !ok {
		t.Fatalf("runtime.Caller failed")
	}
	dir := filepath.Join(filepath.Dir(file), "..", "..", "tests", "fixtures", "spec", "valid")
	abs, err := filepath.Abs(dir)
	if err != nil {
		t.Fatalf("abs: %v", err)
	}
	return abs
}
