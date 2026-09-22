package tlps

import (
	"os"
	"path/filepath"
	"reflect"
	"strings"
	"testing"

	"github.com/nathansandev/tlps/go/lexer"
)

func TestDecoderEnforcesInputLimitWhileReading(t *testing.T) {
	decoder := NewDecoder(strings.NewReader(`const value = "too large";`))
	limits := DefaultLimits()
	limits.MaxInputBytes = 8
	decoder.SetLimits(limits)
	if _, err := decoder.Parse(); err == nil {
		t.Fatal("stream decoder should reject input over the configured byte limit")
	}
}

func TestReferenceConversionHonorsNodeLimit(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxValueNodes = 5
	limits.MaxConversionNodes = 3
	doc, err := ParseWithLimits([]byte(`const base = { value: 1 }; const copy = base;`), limits)
	if err != nil {
		t.Fatal(err)
	}
	var root map[string]any
	if err := doc.Decode(&root); err == nil || !strings.Contains(err.Error(), "conversion") {
		t.Fatalf("Decode error = %v, want bounded conversion error", err)
	}
}

func TestTypedReferenceExpansionHonorsNodeLimit(t *testing.T) {
	input := `
		const leaf = { value: 1 };
		const levelOne = [leaf, leaf];
		const levelTwo = [levelOne, levelOne];
		const copies = [levelTwo, levelTwo];
	`
	limits := DefaultLimits()
	limits.MaxValueNodes = 100
	limits.MaxConversionNodes = 11
	doc, err := ParseWithLimits([]byte(input), limits)
	if err != nil {
		t.Fatal(err)
	}

	var target [][][]map[string]int
	err = doc.DecodeNamed("copies", &target)
	if err == nil || !strings.Contains(err.Error(), "conversion node limit exceeded") {
		t.Fatalf("typed DecodeNamed error = %v, want conversion node limit", err)
	}
	if !strings.HasPrefix(err.Error(), "tlps:") {
		t.Fatalf("typed DecodeNamed error = %v, want source-located error", err)
	}
}

func TestTypedReferenceExpansionAcrossStructFieldsAndMaps(t *testing.T) {
	input := `
		const base = { child: { value: 1 } };
		const values = { first: base, second: base };
	`
	limits := DefaultLimits()
	limits.MaxValueNodes = 100
	limits.MaxConversionNodes = 6
	doc, err := ParseWithLimits([]byte(input), limits)
	if err != nil {
		t.Fatal(err)
	}

	type child struct {
		Value int `tlps:"value"`
	}
	type parent struct {
		Child child `tlps:"child"`
	}
	var target map[string]parent
	if err := doc.DecodeNamed("values", &target); err == nil || !strings.Contains(err.Error(), "conversion node limit exceeded") {
		t.Fatalf("typed map/struct Decode error = %v, want conversion node limit", err)
	}
}

func TestDecodeNamedHasIndependentTraversalBudget(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxValueNodes = 10
	limits.MaxConversionNodes = 4
	doc, err := ParseWithLimits([]byte(`const base = { value: 1 }; const first = base; const second = base;`), limits)
	if err != nil {
		t.Fatal(err)
	}
	type value struct {
		Value int `tlps:"value"`
	}
	var selected value
	if err := doc.DecodeNamed("first", &selected); err != nil {
		t.Fatalf("DecodeNamed should have its own budget: %v", err)
	}
	var root map[string]value
	if err := doc.Decode(&root); err == nil || !strings.Contains(err.Error(), "conversion node limit exceeded") {
		t.Fatalf("aggregate Decode error = %v, want conversion node limit", err)
	}
}

func TestTypedAndGenericDepthLimitsUseExpandedReferences(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxDepth = 3
	doc, err := ParseWithLimits([]byte(`const base = { value: 1 }; const nested = [base];`), limits)
	if err != nil {
		t.Fatal(err)
	}
	doc.limits.MaxDepth = 2
	var typed []map[string]int
	err = doc.DecodeNamed("nested", &typed)
	if err == nil || !strings.Contains(err.Error(), "maximum value depth exceeded") {
		t.Fatalf("typed depth error = %v, want depth limit", err)
	}
	var generic []any
	err = doc.DecodeNamed("nested", &generic)
	if err == nil || !strings.Contains(err.Error(), "maximum value depth exceeded") {
		t.Fatalf("generic depth error = %v, want depth limit", err)
	}
}

func TestExpandedDefaultsConsumeChildDepthBudget(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxDepth = 3
	_, err := ParseWithLimits([]byte(`struct Item { child: array<array<int32>> = [[1]] } const item = Item{}`), limits)
	if err == nil || !strings.Contains(err.Error(), "maximum value depth exceeded") {
		t.Fatalf("default depth error = %v, want expanded child depth limit", err)
	}
}

func TestResolutionAndValidationLimitPhasesRemainDistinct(t *testing.T) {
	tests := []struct {
		name  string
		input string
		set   func(*Limits)
		phase DiagnosticPhase
		code  DiagnosticCode
	}{
		{
			name:  "value depth",
			input: `const value = [1];`,
			set: func(limits *Limits) {
				limits.MaxDepth = 1
			},
			phase: PhaseResolution,
			code:  CodeLimit,
		},
		{
			name:  "type nodes",
			input: `const value: array<int32> = [1];`,
			set: func(limits *Limits) {
				limits.MaxTypeNodes = 1
			},
			phase: PhaseResolution,
			code:  CodeLimit,
		},
		{
			name:  "type depth",
			input: `const value: array<int32> = [1];`,
			set: func(limits *Limits) {
				limits.MaxTypeDepth = 1
			},
			phase: PhaseResolution,
			code:  CodeLimit,
		},
		{
			name:  "validation work",
			input: `const value: array<int32> = [1];`,
			set: func(limits *Limits) {
				limits.MaxValidationWork = 1
			},
			phase: PhaseValidation,
			code:  CodeValidationLimit,
		},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			limits := DefaultLimits()
			test.set(&limits)
			_, err := ParseWithLimits([]byte(test.input), limits)
			if err == nil {
				t.Fatal("limit boundary was accepted")
			}
			diagnostic, ok := DiagnosticOf(err)
			if !ok || diagnostic.Phase != test.phase || diagnostic.Code != test.code {
				t.Fatalf("diagnostic = %#v, want code=%s phase=%s", diagnostic, test.code, test.phase)
			}
		})
	}
}

func TestTraversalBudgetDoesNotChargePointerOrInterfaceWrappers(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxValueNodes = 1
	limits.MaxDepth = 1
	doc, err := ParseWithLimits([]byte(`const value = 1;`), limits)
	if err != nil {
		t.Fatal(err)
	}
	var typed ***int
	if err := doc.DecodeNamed("value", &typed); err != nil {
		t.Fatalf("pointer wrappers consumed value budget: %v", err)
	}
	if typed == nil || *typed == nil || **typed == nil || ***typed != 1 {
		t.Fatalf("decoded pointer chain = %#v, want 1", typed)
	}
	var generic any
	if err := doc.DecodeNamed("value", &generic); err != nil {
		t.Fatalf("interface wrapper consumed value budget: %v", err)
	}
	if generic != Number("1") {
		t.Fatalf("decoded interface = %#v, want Number(1)", generic)
	}
}

func TestIdentifierLimits(t *testing.T) {
	for _, test := range []struct {
		name  string
		input string
	}{
		{name: "const", input: `const verylong = 1;`},
		{name: "struct", input: `struct VeryLong { value = 1 }`},
		{name: "field", input: `struct Item { verylong = 1 }`},
	} {
		t.Run(test.name, func(t *testing.T) {
			limits := DefaultLimits()
			limits.MaxIdentifierBytes = 4
			_, err := ParseWithLimits([]byte(test.input), limits)
			if err == nil || !strings.Contains(err.Error(), "length exceeds configured limit") {
				t.Fatalf("ParseWithLimits error = %v, want identifier limit", err)
			}
			if !strings.HasPrefix(err.Error(), "tlps: 1:") {
				t.Fatalf("ParseWithLimits error = %v, want position", err)
			}
		})
	}
}

// TestParseFileWithLimitsExactAndOverLimit covers file parsing and its
// configured input boundary.
func TestParseFileWithLimitsExactAndOverLimit(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "config.tlps")
	data := []byte(`const value = 1;`)
	if err := os.WriteFile(path, data, 0600); err != nil {
		t.Fatal(err)
	}
	limits := DefaultLimits()
	limits.MaxInputBytes = int64(len(data))
	if _, err := ParseFileWithLimits(path, limits); err != nil {
		t.Fatalf("exact-limit file failed: %v", err)
	}
	limits.MaxInputBytes--
	if _, err := ParseFileWithLimits(path, limits); err == nil {
		t.Fatal("over-limit file should fail")
	}
	if _, err := ParseFileWithLimits(filepath.Join(dir, "missing.tlps"), DefaultLimits()); err == nil || !strings.HasPrefix(err.Error(), "tlps:") {
		t.Fatalf("missing file error = %v, want tlps prefix", err)
	}
}

func TestLimitsNormalizeEveryFieldAndAlias(t *testing.T) {
	defaults := DefaultLimits()
	got := normalizeLimits(Limits{})
	want := defaults
	want.MaxReferenceWork = defaults.MaxConstReferenceWork
	want.MaxDiagnosticRecords = defaults.MaxDiagnostics
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("normalized zero limits = %#v, want %#v", got, want)
	}

	alias := Limits{MaxReferenceWork: 3, MaxDiagnosticRecords: 4}
	alias = normalizeLimits(alias)
	if alias.MaxConstReferenceWork != 3 || alias.MaxReferenceWork != 3 || alias.MaxDiagnostics != 4 || alias.MaxDiagnosticRecords != 4 {
		t.Fatalf("normalized aliases = %#v", alias)
	}
	canonical := Limits{MaxConstReferenceWork: 5, MaxReferenceWork: 6, MaxDiagnostics: 7, MaxDiagnosticRecords: 8}
	canonical = normalizeLimits(canonical)
	if canonical.MaxConstReferenceWork != 5 || canonical.MaxReferenceWork != 5 || canonical.MaxDiagnostics != 7 || canonical.MaxDiagnosticRecords != 7 {
		t.Fatalf("canonical alias precedence = %#v", canonical)
	}
}

func TestLimitBoundaryInputAndOutput(t *testing.T) {
	input := []byte(`const value = 1;`)
	limits := DefaultLimits()
	limits.MaxInputBytes = int64(len(input))
	if _, err := ParseWithLimits(input, limits); err != nil {
		t.Fatalf("input at exact boundary failed: %v", err)
	}
	limits.MaxInputBytes--
	if _, err := ParseWithLimits(input, limits); err == nil {
		t.Fatal("input boundary plus one was accepted")
	} else if diagnostic, ok := DiagnosticOf(err); !ok || diagnostic.Code != CodeInputLimit || diagnostic.Phase != PhaseSyntax {
		t.Fatalf("input limit diagnostic = %#v", err)
	}

	encoded, err := Marshal(map[string]any{"value": 1})
	if err != nil {
		t.Fatal(err)
	}
	limits = DefaultLimits()
	limits.MaxOutputBytes = int64(len(encoded))
	if _, err := MarshalWithLimits(map[string]any{"value": 1}, limits); err != nil {
		t.Fatalf("output at exact boundary failed: %v", err)
	}
	limits.MaxOutputBytes--
	if _, err := MarshalWithLimits(map[string]any{"value": 1}, limits); err == nil {
		t.Fatal("output boundary plus one was accepted")
	} else if diagnostic, ok := DiagnosticOf(err); !ok || diagnostic.Code != CodeOutputLimit || diagnostic.Phase != PhaseEncoding {
		t.Fatalf("output limit diagnostic = %#v", err)
	}
}

func TestLimitBoundaryTokensAndReferences(t *testing.T) {
	input := []byte(`const base = 1; const copy = base;`)
	limits := DefaultLimits()
	limits.MaxTokens = len(lexer.Scan(input))
	if _, err := ParseWithLimits(input, limits); err != nil {
		t.Fatalf("token boundary failed: %v", err)
	}
	limits.MaxTokens--
	if _, err := ParseWithLimits(input, limits); err == nil {
		t.Fatal("token boundary plus one was accepted")
	} else if diagnostic, ok := DiagnosticOf(err); !ok || diagnostic.Code != CodeTokenLimit || diagnostic.Phase != PhaseSyntax {
		t.Fatalf("token limit diagnostic = %#v", err)
	}

	limits = DefaultLimits()
	limits.MaxConstReferenceWork = 1
	if _, err := ParseWithLimits(input, limits); err != nil {
		t.Fatalf("reference boundary failed: %v", err)
	}
	overInput := []byte(`const base = 1; const first = base; const second = base;`)
	if _, err := ParseWithLimits(overInput, limits); err == nil {
		t.Fatal("reference boundary plus one was accepted")
	} else if diagnostic, ok := DiagnosticOf(err); !ok || diagnostic.Code != CodeReferenceLimit || diagnostic.Phase != PhaseResolution {
		t.Fatalf("reference limit diagnostic = %#v", err)
	}
}

func TestNumberLexemeAndOperationLimitsRemainDistinct(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxNumberDigits = 2
	if _, err := ParseWithLimits([]byte(`const value = 1_2;`), limits); err != nil {
		t.Fatalf("number lexeme at exact digit boundary failed: %v", err)
	}
	limits.MaxNumberDigits = 1
	if _, err := ParseWithLimits([]byte(`const value = 1_2;`), limits); err == nil {
		t.Fatal("number lexeme boundary plus one was accepted")
	}

	limits = DefaultLimits()
	limits.MaxNumberExponent = 2
	if _, err := Number("1e3").RationalWithLimits(limits); err == nil {
		t.Fatal("rational exponent boundary plus one was accepted")
	}
	if _, err := Number("1e1000001").Canonical(); err != nil {
		t.Fatalf("unbounded canonical rendering changed: %v", err)
	}
	if _, err := Number("1e3").Float64WithLimits(limits); err == nil {
		t.Fatal("float exponent boundary plus one was accepted")
	}
}

func TestExpandedReferencesAndDefaultsConsumeSharedValueBudget(t *testing.T) {
	input := []byte(`const base = {value: 1}; const copy = base;`)
	limits := DefaultLimits()
	limits.MaxValueNodes = 5
	if _, err := ParseWithLimits(input, limits); err != nil {
		t.Fatalf("reference expansion at exact boundary failed: %v", err)
	}
	limits.MaxValueNodes = 4
	if _, err := ParseWithLimits(input, limits); err == nil {
		t.Fatal("reference expansion boundary plus one was accepted")
	}

	input = []byte(`struct Item { value: int32 = 1 } const first = Item{} const second = Item{}`)
	limits = DefaultLimits()
	limits.MaxValueNodes = 5
	if _, err := ParseWithLimits(input, limits); err != nil {
		t.Fatalf("default expansion at exact boundary failed: %v", err)
	}
	limits.MaxValueNodes = 4
	if _, err := ParseWithLimits(input, limits); err == nil {
		t.Fatal("default expansion boundary plus one was accepted")
	}
}

func TestUnionAttemptsUseOneSharedWorkBudget(t *testing.T) {
	input := []byte(`type Choice = int8 | string; const value: Choice = 1;`)
	limits := DefaultLimits()
	limits.MaxUnionWork = 2
	limits.MaxValueNodes = 100
	if _, err := ParseWithLimits(input, limits); err != nil {
		t.Fatalf("union at exact work boundary failed: %v", err)
	}
	limits.MaxUnionWork = 1
	if _, err := ParseWithLimits(input, limits); err == nil {
		t.Fatal("union work boundary plus one was accepted")
	} else if diagnostic, ok := DiagnosticOf(err); !ok || diagnostic.Code != CodeUnionLimit || diagnostic.Phase != PhaseValidation {
		t.Fatalf("union work diagnostic = %#v", err)
	}
}

func TestDiagnosticAndRelatedSpanBudgetsUseAliases(t *testing.T) {
	for _, test := range []struct {
		name   string
		limits Limits
	}{
		{name: "canonical", limits: Limits{MaxDiagnostics: 1}},
		{name: "alias", limits: Limits{MaxDiagnosticRecords: 1}},
	} {
		t.Run(test.name, func(t *testing.T) {
			_, err := ParseWithLimits([]byte("const first = missing; const second = missing;"), test.limits)
			if err == nil {
				t.Fatal("diagnostic boundary plus one was accepted")
			}
			diagnostics := Diagnostics(err)
			if len(diagnostics) != 2 || !diagnostics[1].IsTruncation() || diagnostics[1].Code != CodeDiagnosticTruncated {
				t.Fatalf("diagnostic truncation = %#v", diagnostics)
			}
		})
	}

	limits := DefaultLimits()
	limits.MaxRelatedSpans = 1
	_, err := ParseWithLimits([]byte("struct Item { value: int32; } struct Item { other: int32; }"), limits)
	if err == nil {
		t.Fatal("duplicate struct should produce a diagnostic")
	}
	diagnostic, ok := DiagnosticOf(err)
	if !ok || len(diagnostic.RelatedSpans) > 1 {
		t.Fatalf("related spans = %#v", diagnostic)
	}
}

func TestSyntaxDiagnosticAccumulationHonorsMaxDiagnostics(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxDiagnostics = 1
	_, err := ParseWithLimits([]byte(`const first = ; const second = ;`), limits)
	if err == nil {
		t.Fatal("malformed input should produce diagnostics")
	}
	diagnostics := Diagnostics(err)
	if len(diagnostics) != 2 {
		t.Fatalf("diagnostic count = %d, want retained cap plus truncation", len(diagnostics))
	}
	truncations := 0
	for _, diagnostic := range diagnostics {
		if diagnostic.IsTruncation() {
			truncations++
		}
	}
	if truncations != 1 {
		t.Fatalf("diagnostics = %#v, want exactly one truncation record", diagnostics)
	}
}

func TestMaxTokensExactBoundaryCountsTriviaIllegalAndRecovery(t *testing.T) {
	cases := []struct {
		name        string
		source      string
		valid       bool
		wantTrivia  bool
		wantIllegal bool
	}{
		{name: "ordinary", source: `const value = 1;`, valid: true},
		{name: "trivia", source: "// leading\nconst value = 1; /* trailing */", valid: true, wantTrivia: true},
		{name: "illegal token", source: `const value = @;`, wantIllegal: true},
		{name: "malformed input", source: `const value = {`, valid: false},
		{name: "recovery", source: `const first = ; const second = 1;`, valid: false},
	}
	for _, test := range cases {
		t.Run(test.name, func(t *testing.T) {
			tokens := lexer.Scan([]byte(test.source))
			if len(tokens) < 2 {
				t.Fatalf("lexer returned %d tokens, want source tokens and EOF", len(tokens))
			}
			if test.wantTrivia {
				found := false
				for _, token := range tokens {
					if token.IsTrivia() {
						found = true
						break
					}
				}
				if !found {
					t.Fatal("trivia source produced no trivia tokens")
				}
			}
			if test.wantIllegal {
				found := false
				for _, token := range tokens {
					if token.Kind == lexer.KindError {
						found = true
						break
					}
				}
				if !found {
					t.Fatal("illegal source produced no illegal token")
				}
			}

			exact := DefaultLimits()
			exact.MaxTokens = len(tokens)
			document, err := ParseWithLimits([]byte(test.source), exact)
			if test.valid {
				if err != nil || document == nil {
					t.Fatalf("exact token boundary failed: document=%v err=%v", document, err)
				}
			} else if err == nil || document != nil {
				t.Fatalf("exact token boundary changed expected parse failure: document=%v err=%v", document, err)
			}
			if err != nil {
				diagnostic, ok := DiagnosticOf(err)
				if !ok || diagnostic.Code == CodeTokenLimit {
					t.Fatalf("exact token boundary reported token limit: %#v", diagnostic)
				}
			}

			over := DefaultLimits()
			over.MaxTokens = len(tokens) - 1
			if _, err := ParseWithLimits([]byte(test.source), over); err == nil {
				t.Fatal("token boundary plus one was accepted")
			} else {
				diagnostic, ok := DiagnosticOf(err)
				if !ok || diagnostic.Code != CodeTokenLimit || diagnostic.Phase != PhaseSyntax {
					t.Fatalf("token boundary diagnostic = %#v", diagnostic)
				}
				wantPosition := tokens[len(tokens)-1].StartPos
				if diagnostic.PrimarySpan.Start != wantPosition {
					t.Fatalf("token boundary position = %#v, want %#v", diagnostic.PrimarySpan.Start, wantPosition)
				}
			}
		})
	}
}
