package lexer

import "strings"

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

// DiagnosticCodeForError classifies a scanner or parser error at the lexical
// boundary. The root package consumes the result as metadata, so rendering
// changes do not affect the public diagnostic code.
func DiagnosticCodeForError(message string) string {
	lower := strings.ToLower(message)
	switch {
	case strings.Contains(lower, "invalid utf-8 in string"):
		return "TLPS1008"
	case strings.Contains(lower, "invalid utf-8"):
		return "TLPS1001"
	case strings.Contains(lower, "byte order mark"):
		return "TLPS1002"
	case strings.Contains(lower, "nul character"):
		return "TLPS1003"
	case strings.Contains(lower, "non-ascii identifier"):
		return "TLPS1004"
	case strings.Contains(lower, "unterminated string"):
		return "TLPS1005"
	case strings.Contains(lower, "unterminated block comment"):
		return "TLPS1006"
	case strings.Contains(lower, "unescaped control"):
		return "TLPS1007"
	case strings.Contains(lower, "truncated numeric escape"):
		return "TLPS1010"
	case strings.Contains(lower, "invalid numeric escape"):
		return "TLPS1011"
	case strings.Contains(lower, "unicode scalar"):
		return "TLPS1012"
	case strings.Contains(lower, "truncated escape"):
		return "TLPS1009"
	case strings.Contains(lower, "unknown escape"):
		return "TLPS1013"
	case strings.Contains(lower, "invalid number") || strings.Contains(lower, "got illegal (\"+\")") || strings.Contains(lower, "got illegal (\".\")"):
		return "TLPS1014"
	case strings.Contains(lower, "expected literal value"), strings.Contains(lower, "expected value"):
		return "TLPS2003"
	case strings.Contains(lower, "expected map key"), strings.Contains(lower, "keyword is not a valid bare object key"):
		return "TLPS2004"
	case strings.Contains(lower, "expected") || strings.HasPrefix(lower, "missing ") || strings.Contains(lower, "illegal character"):
		return "TLPS2001"
	default:
		return "TLPS2001"
	}
}

// DiagnosticPhaseForError identifies the operation that owns a scanner or
// parser error. Semantic stages assign their phases independently.
func DiagnosticPhaseForError(message string) string {
	code := DiagnosticCodeForError(message)
	if strings.HasPrefix(code, "TLPS1") {
		return "lexical"
	}
	return "syntax"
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
