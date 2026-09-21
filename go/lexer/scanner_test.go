package lexer

import (
	"bytes"
	"strings"
	"testing"
	"unicode/utf8"
)

func TestScanReconstructsExactBytes(t *testing.T) {
	cases := []struct {
		name  string
		input string
	}{
		{"empty", ""},
		{"ascii spaces", "  \t  "},
		{"lf only", "a\nb\nc"},
		{"crlf", "const x = 1;\r\nconst y = 2;\r\n"},
		{"cr alone", "a\rb"},
		{"line comment", "const x = 1; // trailing\nconst y = 2"},
		{"block comment", "a /* keep * / text */ b"},
		{"unterminated block", "/* never closed"},
		{"string raw escapes", `"a\"b\n\t\x41\u263A\U0001F600"`},
		{"unterminated string", `"open`},
		{"truncated escape", `"\`},
		{"number spellings", "0 1_000 -3.14 1e-2 1E+10 1."},
		{"keywords and punct", "const struct type enum default true false null = : ! | < > , ; { } [ ]"},
		{"identifiers", "host_name Port2 _x"},
		{"mixed document", "const host = \"localhost\";\n// c\nstruct S { n: int32 = 1 }\n"},
		{"nul byte", "a\x00b"},
		{"bom prefix", "\xef\xbb\xbfconst x = 1"},
		{"invalid utf8", "ok\xffstill"},
		{"invalid utf8 only", "\xff\xfe"},
		{"non-ascii", "const \u4e2d = 1"},
		{"slash alone", "a / b"},
		{"minus alone", "a - b"},
		{"truncated input mid-token", "const x = \"hi"},
		{"crlf inside comment line", "// line\r\nnext"},
		{"nested-looking block", "/* /* still one */ after"},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			src := []byte(tc.input)
			tokens := Scan(src)
			got := Reconstruct(tokens)
			if !bytes.Equal(got, src) {
				t.Fatalf("reconstruct mismatch\n got=%q\nwant=%q\ntokens=%s", got, src, dumpTokens(tokens))
			}
			assertPartition(t, src, tokens)
			assertProgress(t, tokens)
		})
	}
}

func TestScanRawStringAndNumberNotCooked(t *testing.T) {
	tokens := ScanString(`const n = 1_000.25e-2; const s = "a\"b\n";`)
	var number, str Token
	for _, tok := range tokens {
		switch tok.Kind {
		case KindNumber:
			number = tok
		case KindString:
			str = tok
		}
	}
	if number.Text != "1_000.25e-2" {
		t.Fatalf("number text = %q, want raw spelling", number.Text)
	}
	if str.Text != `"a\"b\n"` {
		t.Fatalf("string text = %q, want raw spelling with quotes and escapes", str.Text)
	}
	// Raw spelling keeps escape backslashes; it is not a cooked decoded value.
	if strings.Count(str.Text, `\`) != 2 {
		t.Fatalf("string text lost escape spellings: %q", str.Text)
	}
	if strings.Contains(str.Text, "\n") {
		t.Fatalf("string text was cooked to a real newline: %q", str.Text)
	}
}

func TestScanTriviaRetainsCRLFAndComments(t *testing.T) {
	src := []byte("a\r\n// line\r\n/* block\r\nkeep */\tb")
	tokens := Scan(src)
	if !bytes.Equal(Reconstruct(tokens), src) {
		t.Fatalf("reconstruct failed: %q", Reconstruct(tokens))
	}

	var ws, line, block []Token
	for _, tok := range tokens {
		switch tok.Kind {
		case KindWhitespace:
			ws = append(ws, tok)
		case KindLineComment:
			line = append(line, tok)
		case KindBlockComment:
			block = append(block, tok)
		}
	}
	// Line comments run through, but not including, the next LF. A CR before
	// LF is retained inside the comment text so CRLF bytes are not rewritten.
	if len(line) != 1 || line[0].Text != "// line\r" {
		t.Fatalf("line comment = %#v", line)
	}
	if strings.Contains(line[0].Text, "\n") {
		t.Fatalf("line comment must exclude LF: %q", line[0].Text)
	}
	if len(block) != 1 || block[0].Text != "/* block\r\nkeep */" {
		t.Fatalf("block comment = %#v", block)
	}
	foundCRLF := false
	for _, tok := range ws {
		if strings.Contains(tok.Text, "\r\n") {
			foundCRLF = true
			if tok.Text != "\r\n" && !strings.Contains(tok.Text, "\r\n") {
				t.Fatalf("whitespace lost CRLF bytes: %q", tok.Text)
			}
		}
	}
	if !foundCRLF {
		t.Fatalf("expected CRLF whitespace trivia, tokens=%s", dumpTokens(tokens))
	}
}

func TestScanSpansPartitionWithoutGapsOrOverlaps(t *testing.T) {
	src := []byte("const x = \"hi\"; // c\r\n/*b*/\x00\xff")
	tokens := Scan(src)
	assertPartition(t, src, tokens)
}

func TestScanMalformedProgressAndTermination(t *testing.T) {
	inputs := []string{
		"\x00\x00\x00",
		"\xff\xff\xff",
		"\xef\xbb\xbf\xef\xbb\xbf",
		`"\`,
		`"\u12`,
		"/*",
		"'",
		"\x80\x81",
		string([]byte{0xff, '"', 0x00, '/', '*'}),
	}
	for _, input := range inputs {
		t.Run(shortName(input), func(t *testing.T) {
			src := []byte(input)
			tokens := Scan(src)
			if len(tokens) == 0 || tokens[len(tokens)-1].Kind != KindEOF {
				t.Fatalf("stream must end with EOF: %s", dumpTokens(tokens))
			}
			if !bytes.Equal(Reconstruct(tokens), src) {
				t.Fatalf("reconstruct lost bytes: got %q want %q", Reconstruct(tokens), src)
			}
			assertPartition(t, src, tokens)
			assertProgress(t, tokens)
		})
	}
}

func TestScanBOMInvalidUTF8NUL(t *testing.T) {
	t.Run("bom", func(t *testing.T) {
		tokens := ScanString("\xef\xbb\xbfconst")
		if tokens[0].Kind != KindError || tokens[0].Err != "UTF-8 byte order mark is not allowed" {
			t.Fatalf("BOM token = %#v", tokens[0])
		}
		if tokens[0].Text != "\xef\xbb\xbf" {
			t.Fatalf("BOM text = %q", tokens[0].Text)
		}
		if tokens[0].StartPos.Line != 1 || tokens[0].StartPos.Column != 1 || tokens[0].Span.Start != 0 {
			t.Fatalf("BOM position = %#v span=%#v", tokens[0].StartPos, tokens[0].Span)
		}
	})
	t.Run("invalid utf8", func(t *testing.T) {
		tokens := ScanString("a\xffb")
		var errTok Token
		for _, tok := range tokens {
			if tok.Kind == KindError && tok.Err == "invalid UTF-8" {
				errTok = tok
				break
			}
		}
		if errTok.Text != "\xff" {
			t.Fatalf("invalid UTF-8 token = %#v", errTok)
		}
	})
	t.Run("nul", func(t *testing.T) {
		tokens := ScanString("x\x00y")
		var errTok Token
		for _, tok := range tokens {
			if tok.Kind == KindError && strings.Contains(tok.Err, "NUL") {
				errTok = tok
				break
			}
		}
		if errTok.Text != "\x00" {
			t.Fatalf("NUL token = %#v", errTok)
		}
	})
}

func TestScanKeywordAndPunctKinds(t *testing.T) {
	tokens := ScanString(`const type = true; null struct enum default ! | < >`)
	want := []Kind{
		KindConst, KindWhitespace, KindType, KindWhitespace, KindAssign, KindWhitespace,
		KindBoolean, KindSemicolon, KindWhitespace, KindNull, KindWhitespace,
		KindStruct, KindWhitespace, KindEnum, KindWhitespace, KindDefault, KindWhitespace,
		KindBang, KindWhitespace, KindPipe, KindWhitespace, KindLT, KindWhitespace, KindGT,
		KindEOF,
	}
	if len(tokens) != len(want) {
		t.Fatalf("len=%d want %d; %s", len(tokens), len(want), dumpTokens(tokens))
	}
	for i := range want {
		if tokens[i].Kind != want[i] {
			t.Fatalf("token %d kind=%v want %v (%s)", i, tokens[i].Kind, want[i], dumpTokens(tokens))
		}
	}
}

func TestScanUnterminatedFormsAttachErrors(t *testing.T) {
	cases := []struct {
		input string
		kind  Kind
		err   string
	}{
		{`"abc`, KindString, "unterminated string literal"},
		{`/* abc`, KindBlockComment, "unterminated block comment"},
		{`"\q"`, KindString, "unknown escape sequence"},
		{`"\uD800"`, KindString, "numeric escape is not a Unicode scalar value"},
	}
	for _, tc := range cases {
		t.Run(tc.err, func(t *testing.T) {
			tokens := ScanString(tc.input)
			found := false
			for _, tok := range tokens {
				if tok.Kind == tc.kind && tok.Err == tc.err {
					found = true
					break
				}
			}
			if !found {
				t.Fatalf("missing %s error on %v; %s", tc.err, tc.kind, dumpTokens(tokens))
			}
			if !bytes.Equal(Reconstruct(tokens), []byte(tc.input)) {
				t.Fatalf("reconstruction failed for %q", tc.input)
			}
		})
	}
}

func TestScanHalfOpenByteRanges(t *testing.T) {
	src := []byte("ab")
	tokens := Scan(src)
	// IDENT "ab" then EOF
	if len(tokens) < 2 {
		t.Fatalf("tokens=%s", dumpTokens(tokens))
	}
	tok := tokens[0]
	if tok.Span.Start != 0 || tok.Span.End != 2 || tok.Span.Len() != 2 {
		t.Fatalf("span=%#v", tok.Span)
	}
	if tok.Text != string(src[tok.Span.Start:tok.Span.End]) {
		t.Fatalf("text/span mismatch")
	}
	eof := tokens[len(tokens)-1]
	if eof.Kind != KindEOF || eof.Span.Start != 2 || eof.Span.End != 2 || eof.Text != "" {
		t.Fatalf("EOF=%#v", eof)
	}
}

func TestScannerNextMatchesScan(t *testing.T) {
	src := []byte("const x = 1\r\n//c\n")
	viaAll := Scan(src)
	s := NewScanner(src)
	var viaNext []Token
	for {
		tok := s.Next()
		viaNext = append(viaNext, tok)
		if tok.Kind == KindEOF {
			break
		}
	}
	if len(viaAll) != len(viaNext) {
		t.Fatalf("len All=%d Next=%d", len(viaAll), len(viaNext))
	}
	for i := range viaAll {
		if viaAll[i].Kind != viaNext[i].Kind || viaAll[i].Text != viaNext[i].Text ||
			viaAll[i].Span != viaNext[i].Span || viaAll[i].Err != viaNext[i].Err ||
			viaAll[i].ErrSpan != viaNext[i].ErrSpan {
			t.Fatalf("mismatch at %d: All=%#v Next=%#v", i, viaAll[i], viaNext[i])
		}
	}
}

func TestScanStringErrorSpansUseOffendingBytes(t *testing.T) {
	cases := []struct {
		name  string
		src   string
		want  string
		start int
	}{
		{name: "unknown escape", src: `"\q"`, want: "unknown escape sequence", start: 1},
		{name: "invalid numeric escape", src: `"\u12xz"`, want: "invalid numeric escape", start: 5},
		{name: "surrogate escape", src: `"\uD800"`, want: "numeric escape is not a Unicode scalar value", start: 1},
		{name: "control", src: "\"line\nfeed\"", want: "unescaped control character in string literal", start: 5},
		{name: "unterminated", src: `"unterminated`, want: "unterminated string literal", start: 13},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			var token Token
			for _, candidate := range ScanString(tc.src) {
				if candidate.Kind == KindString {
					token = candidate
					break
				}
			}
			if token.Err != tc.want {
				t.Fatalf("error=%q want %q", token.Err, tc.want)
			}
			if token.ErrSpan.Start != tc.start {
				t.Fatalf("error span=%#v want start %d", token.ErrSpan, tc.start)
			}
		})
	}
}

func TestScanPositionsTrackLines(t *testing.T) {
	tokens := ScanString("a\r\nb")
	var b Token
	for _, tok := range tokens {
		if tok.Kind == KindIdent && tok.Text == "b" {
			b = tok
		}
	}
	if b.StartPos.Line != 2 || b.StartPos.Column != 1 {
		t.Fatalf("b position = %#v, want line 2 col 1", b.StartPos)
	}
	// Byte offset of 'b' is 3 ("a\r\nb").
	if b.Span.Start != 3 {
		t.Fatalf("b offset = %d, want 3", b.Span.Start)
	}
}

func assertPartition(t *testing.T, src []byte, tokens []Token) {
	t.Helper()
	if len(tokens) == 0 || tokens[len(tokens)-1].Kind != KindEOF {
		t.Fatalf("missing trailing EOF: %s", dumpTokens(tokens))
	}
	offset := 0
	for i, tok := range tokens {
		if tok.Kind == KindEOF {
			if i != len(tokens)-1 {
				t.Fatalf("EOF not last at %d", i)
			}
			if tok.Span.Start != len(src) || tok.Span.End != len(src) {
				t.Fatalf("EOF span=%#v want [%d,%d)", tok.Span, len(src), len(src))
			}
			if tok.Text != "" {
				t.Fatalf("EOF text must be empty")
			}
			continue
		}
		if tok.Span.Start != offset {
			t.Fatalf("gap/overlap before token %d: offset=%d span=%#v kind=%s text=%q",
				i, offset, tok.Span, tok.Kind, tok.Text)
		}
		if tok.Span.End < tok.Span.Start {
			t.Fatalf("inverted span at %d: %#v", i, tok.Span)
		}
		if tok.Span.End > len(src) {
			t.Fatalf("span past end at %d: %#v len=%d", i, tok.Span, len(src))
		}
		wantText := string(src[tok.Span.Start:tok.Span.End])
		if tok.Text != wantText {
			t.Fatalf("text/span mismatch at %d: text=%q slice=%q", i, tok.Text, wantText)
		}
		if tok.StartPos.Offset != tok.Span.Start || tok.EndPos.Offset != tok.Span.End {
			t.Fatalf("position offsets mismatch at %d: start=%#v end=%#v span=%#v",
				i, tok.StartPos, tok.EndPos, tok.Span)
		}
		// Non-EOF elements that cover source must make progress except synthetic
		// cases; zero-width non-EOF is not used by this scanner.
		if tok.Span.Empty() {
			t.Fatalf("unexpected empty non-EOF span at %d: %#v", i, tok)
		}
		offset = tok.Span.End
	}
	if offset != len(src) {
		t.Fatalf("partition ended at %d, want %d", offset, len(src))
	}
}

func assertProgress(t *testing.T, tokens []Token) {
	t.Helper()
	prev := -1
	for i, tok := range tokens {
		if tok.Kind == KindEOF {
			continue
		}
		if tok.Span.End <= prev {
			t.Fatalf("no progress at token %d: end=%d prev=%d", i, tok.Span.End, prev)
		}
		if tok.Span.End <= tok.Span.Start {
			t.Fatalf("non-progressing span at %d: %#v", i, tok.Span)
		}
		prev = tok.Span.End
	}
}

func dumpTokens(tokens []Token) string {
	var b strings.Builder
	for i, tok := range tokens {
		if i > 0 {
			b.WriteString(" | ")
		}
		b.WriteString(tok.Kind.String())
		b.WriteByte('[')
		b.WriteString(tok.Text)
		b.WriteByte(']')
		if tok.Err != "" {
			b.WriteByte('!')
			b.WriteString(tok.Err)
		}
	}
	return b.String()
}

func shortName(s string) string {
	if s == "" {
		return "empty"
	}
	var b strings.Builder
	for i := 0; i < len(s) && b.Len() < 24; {
		r, size := utf8.DecodeRuneInString(s[i:])
		if r == utf8.RuneError && size == 1 {
			b.WriteString("\\x")
			const hex = "0123456789abcdef"
			b.WriteByte(hex[s[i]>>4])
			b.WriteByte(hex[s[i]&0xf])
			i++
			continue
		}
		if r < 32 || r == 127 {
			b.WriteString("\\x")
			const hex = "0123456789abcdef"
			b.WriteByte(hex[s[i]>>4])
			b.WriteByte(hex[s[i]&0xf])
			i += size
			continue
		}
		b.WriteRune(r)
		i += size
	}
	return b.String()
}
