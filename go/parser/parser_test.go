package parser

import (
	"bytes"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"

	"github.com/nathansandev/tlps/go/lexer"
)

func TestParseValidDeclarationsAndValues(t *testing.T) {
	cases := []struct {
		name string
		src  string
		want []NodeKind // top-level declaration kinds under document
	}{
		{
			name: "const scalars",
			src:  `const host = "localhost"; const port = 8080; const ok = true; const no = false; const n = null;`,
			want: []NodeKind{KindConstDecl, KindConstDecl, KindConstDecl, KindConstDecl, KindConstDecl},
		},
		{
			name: "typed const",
			src:  `const ports: array<uint16> = [80, 443,];`,
			want: []NodeKind{KindConstDecl},
		},
		{
			name: "struct decl and strict inst",
			src:  `struct Point { x = 0; y = 0 }; const p = Point{x = 1, y = 2,};`,
			want: []NodeKind{KindStructDecl, KindConstDecl},
		},
		{
			name: "forced instantiation",
			src:  `struct S { a = 1 }; const v = S!{a = 2, extra = true};`,
			want: []NodeKind{KindStructDecl, KindConstDecl},
		},
		{
			name: "unknown name still struct inst",
			src:  `const v = Unknown!{x = 1};`,
			want: []NodeKind{KindConstDecl},
		},
		{
			name: "type union enum default",
			src: "type Text = string;\n" +
				"type Choice = string | int8;\n" +
				"enum Mode: string { dev = \"dev\"; prod = \"prod\"; }\n" +
				"const mode: Mode = \"dev\";\n" +
				"default mode;\n",
			want: []NodeKind{KindTypeDecl, KindTypeDecl, KindEnumDecl, KindConstDecl, KindDefaultDecl},
		},
		{
			name: "nested object array",
			src:  `const config = { nested: { value: 3.5 }, list: [1, 2, 3,], };`,
			want: []NodeKind{KindConstDecl},
		},
		{
			name: "optional semicolon omission",
			src:  "const a = 1\nconst b = 2\n",
			want: []NodeKind{KindConstDecl, KindConstDecl},
		},
		{
			name: "tuple type trailing comma",
			src:  `const pair: tuple<string, number,> = ["a", 1.5,];`,
			want: []NodeKind{KindConstDecl},
		},
		{
			name: "map and optional types",
			src:  `const m: map<string> = {}; const o: optional<int32> = null;`,
			want: []NodeKind{KindConstDecl, KindConstDecl},
		},
		{
			name: "reference identifier",
			src:  `const a = 1; const b = a;`,
			want: []NodeKind{KindConstDecl, KindConstDecl},
		},
		{
			name: "quoted object keys and reserved words",
			src:  `const object = { regular: "v", "default": "reserved", "lib-a": "x", };`,
			want: []NodeKind{KindConstDecl},
		},
		{
			name: "struct field typed with default",
			src:  `struct S { name: string = "x"; count: int32 };`,
			want: []NodeKind{KindStructDecl},
		},
		{
			name: "empty document",
			src:  ``,
			want: nil,
		},
		{
			name: "comments only",
			src:  "// only\n/* block */\n",
			want: nil,
		},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			tree := ParseString(tc.src)
			assertReconstruct(t, tree, []byte(tc.src))
			assertPartition(t, tree)
			decls := declarationKinds(tree.Root)
			if len(decls) != len(tc.want) {
				t.Fatalf("decls=%v want %v\n%s", decls, tc.want, dumpTree(tree.Root, 0))
			}
			for i := range tc.want {
				if decls[i] != tc.want[i] {
					t.Fatalf("decl[%d]=%s want %s", i, decls[i], tc.want[i])
				}
			}
		})
	}
}

func TestParseStructInstantiationForms(t *testing.T) {
	src := "const a = Point{};\nconst b = Point!{};\nconst c = Point   {   x = 5  ,   y = 7   };\nconst d = Undeclared{k = 1};\n"
	tree := ParseString(src)
	assertReconstruct(t, tree, []byte(src))

	structs := findKinds(tree.Root, KindValueStruct)
	if len(structs) != 4 {
		t.Fatalf("struct values=%d want 4\n%s", len(structs), dumpTree(tree.Root, 0))
	}
	// Forced form retains bang token.
	forced := structs[1]
	if !containsTokenKind(forced, lexer.KindBang) {
		t.Fatalf("forced instantiation missing bang:\n%s", dumpTree(forced, 0))
	}
	// Undeclared name is still a struct-instantiation node (no semantic error).
	if structs[3].Kind != KindValueStruct {
		t.Fatalf("undeclared Name{} must remain KindValueStruct")
	}
}

func TestParseExactReconstructionValidAndMalformed(t *testing.T) {
	cases := []string{
		``,
		`const x = 1;`,
		"const x = 1;\r\nconst y = 2;\r\n",
		`const s = "a\"b\n\t";`,
		`const n = 1_000.25e-2;`,
		"// c\nconst x = 1 /* mid */ ;",
		`const x = [1, 2, 3,];`,
		`const x = {a: 1, b: 2,};`,
		`struct S { a = 1; b = 2 };`,
		`enum E: string { a = "a"; b = "b"; };`,
		// malformed
		`const`,
		`const x =`,
		`const x = {`,
		`const x = [1, 2`,
		`const x = Point{x = `,
		`struct S { a: `,
		`enum E: string { a = "a", b = "b" }`,
		`const x = { const: 1 }`,
		`const x = {a: 1 b: 2}`,
		`const x = [1 2]`,
		`{{{{`,
		`const x = 1; ;;; const y = 2`,
		"a\x00b",
		"\xef\xbb\xbfconst x = 1",
		"ok\xffstill",
		`"open`,
		`/* never closed`,
		`const x = Unknown{y = 1, z = `,
		"const x = 1\r\nconst y = [1,\r\n",
	}
	for _, src := range cases {
		t.Run(shortName(src), func(t *testing.T) {
			tree := ParseString(src)
			assertReconstruct(t, tree, []byte(src))
			assertPartition(t, tree)
			assertProgress(t, tree)
		})
	}
}

func TestParseMissingDelimitersAndSyntheticTokens(t *testing.T) {
	cases := []struct {
		name    string
		src     string
		missing lexer.Kind
	}{
		{"missing assign", `const x 1;`, lexer.KindAssign},
		{"missing value", `const x = ;`, lexer.KindIdent},
		{"missing rbrace object", `const x = {a: 1`, lexer.KindRBrace},
		{"missing rbrack array", `const x = [1, 2`, lexer.KindRBrack},
		{"missing struct rbrace", `struct S { a = 1`, lexer.KindRBrace},
		{"missing type expr", `const x: = 1;`, lexer.KindIdent},
		{"missing enum member value", `enum E: string { a = }`, lexer.KindString},
		{"missing comma array", `const x = [1 2];`, lexer.KindComma},
		{"missing comma object", `const x = {a: 1 b: 2};`, lexer.KindComma},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			tree := ParseString(tc.src)
			assertReconstruct(t, tree, []byte(tc.src))
			found := false
			for _, leaf := range tree.Leaves() {
				if leaf.IsMissing() && leaf.Expected == tc.missing {
					found = true
					if leaf.Span.Len() != 0 {
						t.Fatalf("synthetic span must be zero-width: %+v", leaf.Span)
					}
				}
			}
			if !found {
				t.Fatalf("expected synthetic missing %s\n%s\ndiags=%v", tc.missing, dumpTree(tree.Root, 0), tree.Diagnostics)
			}
		})
	}
}

func TestParseRetainsUnexpectedAndErrorNodes(t *testing.T) {
	src := `@@@ const x = 1; enum E: string { a = "a", b = "b" };`
	tree := ParseString(src)
	assertReconstruct(t, tree, []byte(src))

	if !tree.HasErrors() {
		t.Fatalf("expected errors for unexpected input")
	}
	errs := findKinds(tree.Root, KindError)
	if len(errs) == 0 {
		t.Fatalf("expected KindError nodes retaining unexpected input\n%s", dumpTree(tree.Root, 0))
	}
	// Comma in enum must be retained, not dropped.
	if !bytes.Contains(tree.Reconstruct(), []byte(",")) {
		t.Fatalf("comma was dropped from reconstruction")
	}
}

func TestParseEnumCommaSeparatorIsErrorNotFieldSep(t *testing.T) {
	src := `enum Mode: string { dev = "dev", prod = "prod" }`
	tree := ParseString(src)
	assertReconstruct(t, tree, []byte(src))
	var sawCommaError bool
	walk(tree.Root, func(n *Node) {
		if n.Kind == KindError && strings.Contains(n.Err, "semicolon") {
			sawCommaError = true
		}
	})
	if !sawCommaError {
		// Also accept error leaf on the comma token itself.
		walk(tree.Root, func(n *Node) {
			if n.Kind == KindError && n.Token.Kind == lexer.KindComma {
				sawCommaError = true
			}
		})
	}
	if !sawCommaError {
		t.Fatalf("expected enum comma separator error\n%s", dumpTree(tree.Root, 0))
	}
}

func TestParseNoProgressGuarantee(t *testing.T) {
	inputs := []string{
		`{{{{`,
		`}}}}`,
		`,,,,`,
		`;;;;`,
		`const const const`,
		`= = =`,
		"\x00\x00\x00",
		"\xff\xff",
		`const x = {{{{`,
		`struct { enum { type {`,
	}
	for _, src := range inputs {
		t.Run(shortName(src), func(t *testing.T) {
			tree := ParseString(src)
			assertReconstruct(t, tree, []byte(src))
			assertProgress(t, tree)
			// Must terminate: root exists and includes EOF leaf.
			leaves := tree.Leaves()
			if len(leaves) == 0 {
				t.Fatalf("empty leaf set")
			}
			if leaves[len(leaves)-1].Kind != KindEOF {
				t.Fatalf("tree must end with EOF leaf, got %s", leaves[len(leaves)-1].Kind)
			}
		})
	}
}

func TestParseKeywordsNotIdentifiers(t *testing.T) {
	src := `const const = 1; struct type { };`
	tree := ParseString(src)
	assertReconstruct(t, tree, []byte(src))
	// Second "const" and "type" in name positions should be error nodes, not silent idents.
	var keywordErrors int
	walk(tree.Root, func(n *Node) {
		if n.Kind == KindError && strings.Contains(n.Err, "keyword") {
			keywordErrors++
		}
	})
	if keywordErrors == 0 {
		t.Fatalf("expected keyword-as-name errors\n%s", dumpTree(tree.Root, 0))
	}
}

func TestParseQuotedKeysAndRawSpellings(t *testing.T) {
	src := "const escaped = \"quote: \\\" slash \\\\ line\\n\";\n" +
		"const n = 1_000.25E-2;\n" +
		"const object = { \"default\": 1, regular: 2 };\n"
	tree := ParseString(src)
	assertReconstruct(t, tree, []byte(src))

	var strText, numText string
	walk(tree.Root, func(n *Node) {
		if n.Kind == KindToken && n.Token.Kind == lexer.KindString && strText == "" {
			strText = n.Token.Text
		}
		if n.Kind == KindToken && n.Token.Kind == lexer.KindNumber && numText == "" {
			numText = n.Token.Text
		}
	})
	if strText != `"quote: \" slash \\ line\n"` {
		t.Fatalf("string spelling cooked or altered: %q", strText)
	}
	if numText != "1_000.25E-2" {
		t.Fatalf("number spelling altered: %q", numText)
	}

	entries := findKinds(tree.Root, KindObjectEntry)
	if len(entries) < 2 {
		t.Fatalf("object entries=%d", len(entries))
	}
}

func TestParseCRLFAndScannerErrors(t *testing.T) {
	src := "const x = 1;\r\nconst y = 2;\r\n\x00\xff"
	tree := ParseString(src)
	assertReconstruct(t, tree, []byte(src))

	var sawScannerErr bool
	walk(tree.Root, func(n *Node) {
		if n.Kind == KindError && n.Token.Kind == lexer.KindError {
			sawScannerErr = true
		}
		if n.Err != "" && (strings.Contains(n.Err, "NUL") || strings.Contains(n.Err, "UTF-8") || strings.Contains(n.Err, "invalid")) {
			sawScannerErr = true
		}
	})
	if !sawScannerErr {
		t.Fatalf("scanner errors must appear as CST error leaves\n%s", dumpTree(tree.Root, 0))
	}
}

func TestParseHalfOpenSpans(t *testing.T) {
	src := `const host = "localhost";`
	tree := ParseString(src)
	assertPartition(t, tree)
	for _, leaf := range tree.Leaves() {
		if leaf.Synthetic || leaf.Kind == KindEOF {
			if leaf.Span.Start != leaf.Span.End && leaf.Kind != KindEOF {
				// EOF is zero-width; synthetic is zero-width.
			}
			if leaf.Synthetic && leaf.Span.Start != leaf.Span.End {
				t.Fatalf("synthetic span not zero-width: %+v", leaf.Span)
			}
			continue
		}
		if leaf.Span.Start > leaf.Span.End {
			t.Fatalf("inverted span %+v", leaf.Span)
		}
		if leaf.Span.End > len(src) {
			t.Fatalf("span past end %+v len=%d", leaf.Span, len(src))
		}
	}
}

func TestParseSharedValidFixtures(t *testing.T) {
	dir := fixtureDir(t, "tests/fixtures/spec/valid")
	entries, err := os.ReadDir(dir)
	if err != nil {
		t.Fatalf("read fixtures: %v", err)
	}
	for _, e := range entries {
		if e.IsDir() || !strings.HasSuffix(e.Name(), ".tlps") {
			continue
		}
		name := e.Name()
		t.Run(name, func(t *testing.T) {
			src, err := os.ReadFile(filepath.Join(dir, name))
			if err != nil {
				t.Fatal(err)
			}
			tree := Parse(src)
			assertReconstruct(t, tree, src)
			assertPartition(t, tree)
			assertProgress(t, tree)
		})
	}
}

func TestParseFuzzParserSeeds(t *testing.T) {
	dir := fixtureDir(t, "tests/fixtures/fuzz/parser")
	entries, err := os.ReadDir(dir)
	if err != nil {
		t.Skipf("fuzz parser fixtures unavailable: %v", err)
	}
	for _, e := range entries {
		if e.IsDir() || !strings.HasSuffix(e.Name(), ".tlps") {
			continue
		}
		name := e.Name()
		t.Run(name, func(t *testing.T) {
			src, err := os.ReadFile(filepath.Join(dir, name))
			if err != nil {
				t.Fatal(err)
			}
			tree := Parse(src)
			assertReconstruct(t, tree, src)
			assertPartition(t, tree)
			assertProgress(t, tree)
		})
	}
}

func TestParseTokensAPI(t *testing.T) {
	src := []byte(`const x = 1;`)
	tokens := lexer.Scan(src)
	tree := ParseTokens(src, tokens)
	assertReconstruct(t, tree, src)
	if len(tree.Tokens) != len(tokens) {
		t.Fatalf("tokens not retained")
	}
}

func TestParseDiagnosticLimitRetainsOneTruncationRecord(t *testing.T) {
	src := []byte(`const first = ; const second = ;`)
	tree := ParseTokensWithDiagnosticLimit(src, lexer.Scan(src), 1)
	if len(tree.Diagnostics) != 2 {
		t.Fatalf("diagnostics = %d, want retained cap plus truncation", len(tree.Diagnostics))
	}
	truncations := 0
	for _, diagnostic := range tree.Diagnostics {
		if diagnostic.Code == "TLPS9001" {
			truncations++
		}
	}
	if truncations != 1 || tree.Diagnostics[1].Message != "diagnostic limit reached; further diagnostics suppressed" {
		t.Fatalf("diagnostics = %#v, want one deterministic truncation record", tree.Diagnostics)
	}
}

func TestParseDefaultIsDeclarationSyntactically(t *testing.T) {
	// Final-position semantics are resolver concerns; parser accepts default anywhere.
	src := `default early; const x = 1; default x;`
	tree := ParseString(src)
	assertReconstruct(t, tree, []byte(src))
	decls := declarationKinds(tree.Root)
	if len(decls) != 3 || decls[0] != KindDefaultDecl || decls[2] != KindDefaultDecl {
		t.Fatalf("decls=%v", decls)
	}
}

func TestParseDuplicatePunctuation(t *testing.T) {
	src := `const x = {a: 1,, b: 2}; const y = [1,,2]; const z = S{a = 1,,};`
	tree := ParseString(src)
	assertReconstruct(t, tree, []byte(src))
	if !tree.HasErrors() {
		t.Fatalf("expected errors for duplicate commas")
	}
}

func TestParseIncompleteDeclarations(t *testing.T) {
	cases := []string{
		`const`,
		`const x`,
		`const x:`,
		`const x: string`,
		`const x: string =`,
		`struct`,
		`struct S`,
		`struct S {`,
		`type`,
		`type T`,
		`type T =`,
		`enum`,
		`enum E`,
		`enum E:`,
		`enum E: string`,
		`enum E: string {`,
		`default`,
		`default `,
	}
	for _, src := range cases {
		t.Run(shortName(src), func(t *testing.T) {
			tree := ParseString(src)
			assertReconstruct(t, tree, []byte(src))
			assertProgress(t, tree)
			// Incomplete forms should produce missing and/or error nodes.
			if !tree.HasErrors() && countMissing(tree) == 0 {
				t.Fatalf("expected recovery markers\n%s", dumpTree(tree.Root, 0))
			}
		})
	}
}

func TestParseTypeNullName(t *testing.T) {
	src := `const n: null = null;`
	tree := ParseString(src)
	assertReconstruct(t, tree, []byte(src))
	names := findKinds(tree.Root, KindTypeName)
	if len(names) == 0 {
		t.Fatalf("expected type name for null\n%s", dumpTree(tree.Root, 0))
	}
}

func TestParseMisplacedDelimiters(t *testing.T) {
	src := `const x = 1}; struct S { a = 1 ]; const y = (1);`
	tree := ParseString(src)
	assertReconstruct(t, tree, []byte(src))
	assertProgress(t, tree)
}

// --- helpers ---

func assertReconstruct(t *testing.T, tree *Tree, src []byte) {
	t.Helper()
	got := tree.Reconstruct()
	if !bytes.Equal(got, src) {
		t.Fatalf("reconstruct mismatch\n got=%q\nwant=%q\n%s", got, src, dumpTree(tree.Root, 0))
	}
}

func assertPartition(t *testing.T, tree *Tree) {
	t.Helper()
	src := tree.Source
	var covered []bool
	if len(src) > 0 {
		covered = make([]bool, len(src))
	}
	for _, leaf := range tree.Leaves() {
		if leaf.Synthetic || leaf.Kind == KindEOF || leaf.Kind == KindMissing {
			continue
		}
		if leaf.Span.Start < 0 || leaf.Span.End > len(src) || leaf.Span.Start > leaf.Span.End {
			t.Fatalf("bad leaf span %+v text=%q", leaf.Span, leaf.Token.Text)
		}
		if leaf.Span.Len() != len(leaf.Token.Text) {
			t.Fatalf("span len %d != text len %d for %q", leaf.Span.Len(), len(leaf.Token.Text), leaf.Token.Text)
		}
		for i := leaf.Span.Start; i < leaf.Span.End; i++ {
			if covered[i] {
				t.Fatalf("overlap at byte %d", i)
			}
			covered[i] = true
		}
	}
	for i, ok := range covered {
		if !ok {
			t.Fatalf("gap at byte %d (0x%02x)", i, src[i])
		}
	}
}

func assertProgress(t *testing.T, tree *Tree) {
	t.Helper()
	leaves := tree.Leaves()
	prevEnd := -1
	for _, leaf := range leaves {
		if leaf.Synthetic || leaf.Kind == KindMissing {
			// Zero-width; may share offset with next real token.
			continue
		}
		if leaf.Kind == KindEOF {
			continue
		}
		if leaf.Span.Start < prevEnd {
			t.Fatalf("leaf went backwards: span=%+v prevEnd=%d", leaf.Span, prevEnd)
		}
		// Real leaves must cover at least one byte, or be empty only if text empty.
		if leaf.Span.End < leaf.Span.Start {
			t.Fatalf("inverted span %+v", leaf.Span)
		}
		prevEnd = leaf.Span.End
	}
}

func declarationKinds(root *Node) []NodeKind {
	var out []NodeKind
	if root == nil {
		return out
	}
	for _, c := range root.Children {
		switch c.Kind {
		case KindConstDecl, KindStructDecl, KindTypeDecl, KindEnumDecl, KindDefaultDecl:
			out = append(out, c.Kind)
		}
	}
	return out
}

func findKinds(n *Node, kind NodeKind) []*Node {
	var out []*Node
	walk(n, func(x *Node) {
		if x.Kind == kind {
			out = append(out, x)
		}
	})
	return out
}

func countMissing(tree *Tree) int {
	n := 0
	for _, leaf := range tree.Leaves() {
		if leaf.IsMissing() {
			n++
		}
	}
	return n
}

func containsTokenKind(n *Node, k lexer.Kind) bool {
	found := false
	walk(n, func(x *Node) {
		if (x.Kind == KindToken || x.Kind == KindError) && x.Token.Kind == k {
			found = true
		}
	})
	return found
}

func walk(n *Node, fn func(*Node)) {
	if n == nil {
		return
	}
	fn(n)
	for _, c := range n.Children {
		walk(c, fn)
	}
}

func dumpTree(n *Node, depth int) string {
	if n == nil {
		return "<nil>"
	}
	var b strings.Builder
	indent := strings.Repeat("  ", depth)
	switch {
	case n.Synthetic:
		b.WriteString(indent + "MISSING " + n.Expected.String() + "\n")
	case n.Kind == KindTrivia || n.Kind == KindToken || n.Kind == KindEOF || (n.Kind == KindError && len(n.Children) == 0):
		b.WriteString(indent + n.Kind.String() + " " + n.Token.Kind.String() + " " + quote(n.Token.Text))
		if n.Err != "" {
			b.WriteString(" err=" + quote(n.Err))
		}
		b.WriteString("\n")
	default:
		b.WriteString(indent + n.Kind.String())
		if n.Err != "" {
			b.WriteString(" err=" + quote(n.Err))
		}
		b.WriteString("\n")
		for _, c := range n.Children {
			b.WriteString(dumpTree(c, depth+1))
		}
	}
	return b.String()
}

func quote(s string) string {
	return `"` + strings.ReplaceAll(strings.ReplaceAll(s, `\`, `\\`), `"`, `\"`) + `"`
}

func shortName(s string) string {
	s = strings.ReplaceAll(s, "\n", "\\n")
	s = strings.ReplaceAll(s, "\r", "\\r")
	s = strings.ReplaceAll(s, "\x00", "\\0")
	if len(s) > 40 {
		s = s[:40] + "..."
	}
	if s == "" {
		return "empty"
	}
	return s
}

func fixtureDir(t *testing.T, rel string) string {
	t.Helper()
	_, file, _, ok := runtime.Caller(0)
	if !ok {
		t.Fatal("runtime.Caller failed")
	}
	// go/parser -> repo root
	root := filepath.Clean(filepath.Join(filepath.Dir(file), "..", ".."))
	return filepath.Join(root, rel)
}
