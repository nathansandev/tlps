package lexer

import (
	"strings"
	"testing"

	"github.com/nathansandev/tlps/go/token"
)

func TestLexerUnterminatedStringDoesNotPanic(t *testing.T) {
	for _, input := range []string{`"`, `"\`} {
		t.Run(input, func(t *testing.T) {
			lex := New(input)
			tok := lex.NextToken()
			if tok.Type != token.ILLEGAL {
				t.Fatalf("token type = %v, want illegal", tok.Type)
			}
		})
	}
}

func TestLexerRejectsUnterminatedLiterals(t *testing.T) {
	for _, test := range []struct {
		name  string
		input string
		want  string
		col   int
	}{
		{name: "string", input: `const value = "unterminated`, want: "unterminated string literal", col: 15},
		{name: "block comment", input: `/* unterminated`, want: "unterminated block comment", col: 1},
	} {
		t.Run(test.name, func(t *testing.T) {
			l := New(test.input)
			tok := l.NextToken()
			for tok.Type != token.ILLEGAL && tok.Type != token.EOF {
				tok = l.NextToken()
			}
			if tok.Type != token.ILLEGAL || tok.Literal != test.want {
				t.Fatalf("token = %#v, want lexical error %q", tok, test.want)
			}
			pos, message := l.Err()
			if message != test.want || pos.Line != 1 || pos.Column != test.col {
				t.Fatalf("lexer error = %v, %q", pos, message)
			}
		})
	}
}

func TestLexerInventoryAndStrictLiterals(t *testing.T) {
	l := New(`const type = true; ! | < > type enum "é\u263A\b" 1_000.25e-2`)
	want := []token.TokenType{token.CONST, token.TYPE, token.ASSIGN, token.BOOLEAN, token.SEMICOLON, token.BANG, token.PIPE, token.LT, token.GT, token.TYPE, token.ENUM, token.STRING, token.NUMBER, token.EOF}
	for i, typ := range want {
		got := l.NextToken()
		if got.Type != typ {
			t.Fatalf("token %d = %v (%q), want %v", i, got.Type, got.Literal, typ)
		}
	}
	if got := New(`"a\"b"`).NextToken().Literal; got != `a"b` {
		t.Fatalf("escaped quote = %q", got)
	}
	for _, input := range []string{`"\q"`, `"\uD800"`, `"\U00110000"`, "\"line\nfeed\"", "1.", "1e+", "1_", "0x10"} {
		got := New(input).NextToken()
		if got.Type != token.ILLEGAL {
			t.Errorf("%q token = %#v, want lexical error", input, got)
		}
	}
}

func TestLexerRejectsBOMAndInvalidUTF8Positionally(t *testing.T) {
	if tok := New("\ufeffconst x = 1;").NextToken(); tok.Type != token.ILLEGAL || tok.Position.Line != 1 || tok.Position.Column != 1 {
		t.Fatalf("BOM token = %#v", tok)
	}
	input := string([]byte("const x = 1;\r\n\xff"))
	l := New(input)
	tok := l.NextToken()
	if tok.Type != token.ILLEGAL || tok.Position.Line != 2 || tok.Position.Column != 1 {
		t.Fatalf("invalid UTF-8 token = %#v", tok)
	}
	if tok := New("const x = 1;\x00 const y = 2;").NextToken(); tok.Type != token.CONST {
		t.Fatalf("NUL prefix unexpectedly changed first token = %#v", tok)
	}
	l = New("const x = 1;\x00 const y = 2;")
	for tok := l.NextToken(); tok.Type != token.EOF; tok = l.NextToken() {
		if tok.Type == token.ILLEGAL && strings.Contains(tok.Literal, "NUL") {
			return
		}
	}
	t.Fatal("embedded NUL was not rejected")
}

func TestLexerRejectsNonASCIIIdentifiers(t *testing.T) {
	for _, input := range []string{
		`const 🚀_port = 9000;`,
		`const 用户数量 = 100;`,
	} {
		t.Run(input, func(t *testing.T) {
			l := New(input)
			tok := l.NextToken()
			for tok.Type != token.ILLEGAL && tok.Type != token.EOF {
				tok = l.NextToken()
			}
			if tok.Type != token.ILLEGAL || tok.Literal != "non-ASCII identifier character" {
				t.Fatalf("token = %#v, want non-ASCII identifier error", tok)
			}
		})
	}
}
