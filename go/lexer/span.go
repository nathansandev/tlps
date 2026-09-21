package lexer

import "fmt"

// Position is a 1-based line and column location plus a 0-based byte offset.
// Columns advance by decoded rune width; each invalid UTF-8 byte counts as one
// column unit. Offset is always a byte index into the original source.
type Position struct {
	Line   int
	Column int
	Offset int
}

// ByteOffset returns the UTF-8 byte offset represented by the position.
func (p Position) ByteOffset() int { return p.Offset }

// String returns "line:column".
func (p Position) String() string {
	return fmt.Sprintf("%d:%d", p.Line, p.Column)
}

// Span is a half-open byte range [Start, End) into the original source.
// Adjacent spans partition the input without gaps or overlaps.
type Span struct {
	Start int
	End   int
}

// Len returns the number of bytes covered by the span.
func (s Span) Len() int {
	if s.End < s.Start {
		return 0
	}
	return s.End - s.Start
}

// Empty reports whether the span covers no bytes.
func (s Span) Empty() bool {
	return s.End <= s.Start
}
