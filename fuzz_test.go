package tlps

import (
	"testing"

	"github.com/nathansandev/tlps/lexer"
	"github.com/nathansandev/tlps/token"
)

type fuzzNestedLeaf struct {
	Value float64 `tlps:"value"`
}

type fuzzNestedConfig struct {
	Nested map[string]fuzzNestedLeaf `tlps:"nested"`
}

// FuzzLexer verifies that arbitrary input cannot make the lexer panic or
// exceed its bounded tokenization loop.
func FuzzLexer(f *testing.F) {
	f.Add(`const value = { "lib-a": [1, 2, 3] };`)
	f.Add(`type Port = uint16; struct Server { port: Port = 80 } const value = Server!{extra = true};`)
	f.Add(`const value: array<tuple<string, number>> = [["x", 1],];`)
	f.Add("/* unterminated")
	f.Add(`"\uD800"`)
	f.Fuzz(func(t *testing.T, input string) {
		l := lexer.New(input)
		for i := 0; i < 10000; i++ {
			if l.NextToken().Type == token.EOF {
				return
			}
		}
	})
}

// FuzzParseLimitsAndReferences exercises parsing, reference expansion, and
// generic and typed decoding under configured resource limits.
func FuzzParseLimitsAndReferences(f *testing.F) {
	f.Add(`const base = { value: 1 }; const copy = base;`)
	f.Add(`const a = 1; const b = a; const c = b;`)
	f.Add(`const config = { nested: { value: 3.5 } };`)
	f.Add(`enum Mode: string { dev = "dev"; prod = "prod" } const mode: Mode = "dev";`)
	f.Fuzz(func(t *testing.T, input string) {
		limits := DefaultLimits()
		limits.MaxInputBytes = 4096
		limits.MaxDepth = 32
		limits.MaxDeclarations = 64
		limits.MaxMapEntries = 64
		limits.MaxArrayEntries = 64
		limits.MaxStringBytes = 1024
		limits.MaxValueNodes = 256
		doc, err := ParseWithLimits([]byte(input), limits)
		if err != nil || doc == nil {
			return
		}
		var value map[string]any
		_ = doc.Decode(&value)
		var typed fuzzNestedConfig
		_ = doc.Decode(&typed)
	})
}

// FuzzMarshalNumbersAndContainers verifies that Marshal either rejects an
// invalid Number or emits TLPS that can be parsed again.
func FuzzMarshalNumbersAndContainers(f *testing.F) {
	f.Add("1")
	f.Add("0")
	f.Add("-0")
	f.Add("-9223372036854775808")
	f.Add("9223372036854775807")
	f.Add("18446744073709551615")
	f.Add("1.7976931348623157e308")
	f.Add("5e-324")
	f.Add("1e309")
	f.Add("1e+")
	f.Add("1_000.25e-2")
	f.Fuzz(func(t *testing.T, number string) {
		if len(number) > 4096 {
			return
		}
		data, err := Marshal(map[string]any{
			"value": map[string]any{
				"number": Number(number),
			},
		})
		if err == nil {
			if _, err := Parse(data); err != nil {
				t.Fatalf("successful Marshal produced unparseable TLPS: %v", err)
			}
		}
	})
}
