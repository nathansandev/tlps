package tlps

import (
	"errors"
	"strings"
	"testing"
)

func TestDiagnosticCodeAndPhaseRemainStructured(t *testing.T) {
	err := &DiagnosticError{
		msg:      "rendered wording may change",
		code:     CodeUnknownReference,
		phase:    PhaseResolution,
		cause:    ErrUnknownReference,
		severity: SeverityError,
	}
	diagnostic, ok := DiagnosticOf(err)
	if !ok || diagnostic.Code != CodeUnknownReference || diagnostic.Phase != PhaseResolution {
		t.Fatalf("diagnostic = %#v, want structured code and phase", diagnostic)
	}
	if !errors.Is(err, ErrUnknownReference) || !errors.Is(diagnostic.Cause, ErrUnknownReference) {
		t.Fatal("matching cause was not preserved")
	}
	if diagnostic.IsTruncation() {
		t.Fatal("ordinary diagnostic reported truncation")
	}
}

func TestDiagnosticCodeNumericParsing(t *testing.T) {
	if got := CodeDiagnosticTruncated.Numeric(); got != 9001 {
		t.Fatalf("numeric code = %d, want 9001", got)
	}
	if got := DiagnosticCode("TLPS").Numeric(); got != 0 {
		t.Fatalf("short code numeric = %d, want 0", got)
	}
	if got := DiagnosticCode("X9001").Numeric(); got != 0 {
		t.Fatalf("unprefixed code numeric = %d, want 0", got)
	}
}

func TestDiagnosticsDefensivelyExposeRelatedOriginData(t *testing.T) {
	err := &DiagnosticError{
		msg:      "failure",
		code:     CodeSyntax,
		phase:    PhaseSyntax,
		origin:   "parser",
		related:  []RelatedSpan{{Label: "first"}},
		severity: SeverityError,
	}
	first := Diagnostics(err)
	if len(first) != 1 || first[0].Origin != "parser" || len(first[0].RelatedSpans) != 1 {
		t.Fatalf("diagnostic exposure = %#v", first)
	}
	first[0].Origin = "changed"
	first[0].Related[0].Label = "changed"
	first[0].RelatedSpans[0].Label = "changed"
	second := Diagnostics(err)
	if second[0].Origin != "parser" || second[0].Related[0].Label != "first" || second[0].RelatedSpans[0].Label != "first" {
		t.Fatalf("diagnostic exposure was mutable: %#v", second)
	}
}

func TestErrorContextFormatting(t *testing.T) {
	tests := []struct {
		name        string
		input       string
		wantLine    string
		wantContext bool
	}{
		{
			name:        "invalid syntax - has context",
			input:       "const port = @;",
			wantLine:    "1 | const port = @;",
			wantContext: true,
		},
		{
			name:        "missing value - has context",
			input:       "const host = ;",
			wantLine:    "1 | const host = ;",
			wantContext: true,
		},
		{
			name:        "type mismatch in const - retains context",
			input:       `const value = { port: "string" };`,
			wantLine:    `1 | const value = { port: "string" };`,
			wantContext: true,
		},
		{
			name:        "type mismatch via default - retains context",
			input:       `const port = "string"; default port;`,
			wantLine:    `1 | const port = "string"; default port;`,
			wantContext: true,
		},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			var cfg struct {
				Port  float64 `tlps:"port"`
				Value struct {
					Port float64 `tlps:"port"`
				} `tlps:"value"`
			}

			err := Unmarshal([]byte(tt.input), &cfg)
			if err == nil {
				t.Fatal("expected error, got nil")
			}

			errMsg := err.Error()

			if tt.wantContext {
				if !strings.Contains(errMsg, tt.wantLine) {
					t.Errorf("error should contain source line\nwant: %s\ngot: %s", tt.wantLine, errMsg)
				}
				if !strings.Contains(errMsg, "^") {
					t.Errorf("error should contain caret marker, got: %s", errMsg)
				}
				if strings.Contains(errMsg, "0:0") {
					t.Errorf("error should have valid position, got: %s", errMsg)
				}
			} else {
				if strings.Contains(errMsg, "1 |") {
					t.Errorf("stored value error should not contain source context, got: %s", errMsg)
				}
				if strings.Contains(errMsg, "^") {
					t.Errorf("stored value error should not contain caret marker, got: %s", errMsg)
				}
			}
		})
	}
}

func TestStructErrorContext(t *testing.T) {
	cases := []struct {
		name     string
		input    string
		cause    error
		mustHave string
	}{
		{"unknown field has position and field name", `
			struct Point { x = 0; y = 0 }
			const p = Point{z = 5}
		`, ErrUnknownField, "z"},
		{"unknown struct has position and type name", `const p = Bad{ x = 1 }`, ErrUnknownStruct, "Bad"},
		{"duplicate struct has position and marker", `
			struct Weapon { name = "" }
			struct Weapon { damage = 0 }
		`, ErrDuplicateStructDefinition, "duplicate"},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			var cfg struct {
				P structDefPoint `tlps:"p"`
			}
			err := assertUnmarshalError(t, tc.input, &cfg, tc.cause)
			assertPositionalError(t, err, tc.mustHave)
		})
	}
}

func TestParserRejectsUnterminatedLiterals(t *testing.T) {
	for _, test := range []struct {
		name  string
		input string
		want  string
	}{
		{name: "string", input: `const value = "unterminated`, want: "unterminated string literal"},
		{name: "block comment", input: `/* unterminated`, want: "unterminated block comment"},
	} {
		t.Run(test.name, func(t *testing.T) {
			if _, err := Parse([]byte(test.input)); err == nil || !strings.Contains(err.Error(), test.want) {
				t.Fatalf("Parse error = %v, want %q", err, test.want)
			}
		})
	}
}

func TestUnmarshalDuplicateConst(t *testing.T) {
	input := `
		const x = 1;
		const x = 2;
	`

	var cfg map[string]any
	_ = assertUnmarshalError(t, input, &cfg, ErrDuplicateDeclaration)
}
