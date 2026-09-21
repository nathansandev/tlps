package lexer

// Token is one lossless stream element: a significant token, trivia, an error
// record that still retains source bytes, or the terminal EOF marker.
//
// Text is the exact source spelling for the half-open Span. For KindString it
// includes the surrounding quotes and raw escape sequences. For KindNumber it
// is the exact numeric spelling (underscores, exponent case, and sign). EOF has
// empty Text and a zero-width span at the end of the source.
//
// Err is a non-empty lexical diagnostic when the element is rejected or
// malformed. ErrSpan identifies the precise half-open source range that
// caused Err. Bytes are never dropped to report the error.
type Token struct {
	Kind     Kind
	Span     Span
	Text     string
	StartPos Position
	EndPos   Position
	Err      string
	ErrSpan  Span
}

// IsTrivia reports whether this element is whitespace or a comment.
func (t Token) IsTrivia() bool {
	return t.Kind.IsTrivia()
}

// HasError reports whether a lexical diagnostic is attached.
func (t Token) HasError() bool {
	return t.Err != ""
}

// ErrorSpan returns the source range associated with Err. It is empty when no
// lexical error is attached.
func (t Token) ErrorSpan() Span {
	if t.Err == "" {
		return Span{}
	}
	return t.ErrSpan
}

// Reconstruct returns the original source bytes by concatenating Text of every
// non-EOF element in order. The result matches the scanner input byte-for-byte
// when the slice is a complete ordered stream from Scan, ScanString, or All.
func Reconstruct(tokens []Token) []byte {
	n := 0
	for _, tok := range tokens {
		if tok.Kind == KindEOF {
			continue
		}
		n += len(tok.Text)
	}
	out := make([]byte, 0, n)
	for _, tok := range tokens {
		if tok.Kind == KindEOF {
			continue
		}
		out = append(out, tok.Text...)
	}
	return out
}
