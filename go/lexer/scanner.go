// Package lexer implements the lossless lexical stage for TLPS source.
package lexer

import "unicode/utf8"

// Scanner is a lossless, byte-oriented source scanner.
// It never converts the full input to []rune. Every source byte appears in
// exactly one non-EOF token or trivia Text. String values are not cooked and
// numbers are not classified beyond greedy lexeme extent.
type Scanner struct {
	src    []byte
	pos    int
	line   int
	column int
	// bomChecked is set after the optional leading BOM probe.
	bomChecked bool
}

// NewScanner creates a lossless scanner over src. The slice is retained as the
// source of truth for spans; callers must not mutate it while scanning.
func NewScanner(src []byte) *Scanner {
	return &Scanner{
		src:    src,
		line:   1,
		column: 1,
	}
}

// NewScannerString creates a lossless scanner over the UTF-8 (or arbitrary)
// bytes of s.
func NewScannerString(s string) *Scanner {
	return NewScanner([]byte(s))
}

// Scan returns the complete ordered lossless stream for src, including trivia
// and a final KindEOF element. Concatenating non-EOF Text reconstructs src.
func Scan(src []byte) []Token {
	return NewScanner(src).All()
}

// ScanString is Scan for a string source.
func ScanString(s string) []Token {
	return NewScannerString(s).All()
}

// All drains the scanner into a complete ordered stream ending with KindEOF.
func (s *Scanner) All() []Token {
	var out []Token
	for {
		tok := s.Next()
		out = append(out, tok)
		if tok.Kind == KindEOF {
			return out
		}
	}
}

// Next returns the next lossless element (token, trivia, or error record).
// After KindEOF is returned, further calls continue to return KindEOF.
func (s *Scanner) Next() Token {
	if s.pos >= len(s.src) {
		return s.eofToken()
	}

	if !s.bomChecked {
		s.bomChecked = true
		if tok, ok := s.scanBOM(); ok {
			return tok
		}
	}

	start := s.mark()
	b := s.src[s.pos]

	switch {
	case b == ' ' || b == '\t' || b == '\n' || b == '\r':
		return s.scanWhitespace(start)
	case b == '/':
		return s.scanSlash(start)
	case b == '"':
		return s.scanString(start)
	case b == '-':
		if s.pos+1 < len(s.src) && isASCIIDigit(s.src[s.pos+1]) {
			return s.scanNumber(start)
		}
		return s.scanSingleError(start, "illegal character")
	case isASCIIDigit(b):
		return s.scanNumber(start)
	case isIdentStart(b):
		return s.scanIdent(start)
	case b == 0:
		s.advanceByte()
		return s.finish(start, KindError, "NUL character is not allowed in source")
	case isPunctByte(b):
		return s.scanPunct(start, b)
	case b >= 0x80:
		return s.scanNonASCII(start)
	default:
		return s.scanSingleError(start, "illegal character")
	}
}

type mark struct {
	pos    int
	line   int
	column int
}

func (s *Scanner) mark() mark {
	return mark{pos: s.pos, line: s.line, column: s.column}
}

func (s *Scanner) eofToken() Token {
	pos := Position{Line: s.line, Column: s.column, Offset: s.pos}
	return Token{
		Kind:     KindEOF,
		Span:     Span{Start: s.pos, End: s.pos},
		StartPos: pos,
		EndPos:   pos,
	}
}

func (s *Scanner) finish(start mark, kind Kind, errMsg string) Token {
	errSpan := Span{}
	if errMsg != "" {
		errSpan = Span{Start: start.pos, End: start.pos}
	}
	return s.finishWithErrorSpan(start, kind, errMsg, errSpan)
}

func (s *Scanner) finishWithErrorSpan(start mark, kind Kind, errMsg string, errSpan Span) Token {
	endPos := Position{Line: s.line, Column: s.column, Offset: s.pos}
	text := string(s.src[start.pos:s.pos])
	return Token{
		Kind:     kind,
		Span:     Span{Start: start.pos, End: s.pos},
		Text:     text,
		StartPos: Position{Line: start.line, Column: start.column, Offset: start.pos},
		EndPos:   endPos,
		Err:      errMsg,
		ErrSpan:  errSpan,
	}
}

func (s *Scanner) scanBOM() (Token, bool) {
	if len(s.src) < 3 {
		return Token{}, false
	}
	if s.src[0] != 0xef || s.src[1] != 0xbb || s.src[2] != 0xbf {
		return Token{}, false
	}
	start := s.mark()
	s.advanceByte()
	s.advanceByte()
	s.advanceByte()
	return s.finish(start, KindError, "UTF-8 byte order mark is not allowed"), true
}

func (s *Scanner) scanWhitespace(start mark) Token {
	for s.pos < len(s.src) {
		b := s.src[s.pos]
		if b != ' ' && b != '\t' && b != '\n' && b != '\r' {
			break
		}
		s.advanceByte()
	}
	return s.finish(start, KindWhitespace, "")
}

func (s *Scanner) scanSlash(start mark) Token {
	if s.pos+1 >= len(s.src) {
		s.advanceByte()
		return s.finish(start, KindError, "illegal character")
	}
	next := s.src[s.pos+1]
	switch next {
	case '/':
		return s.scanLineComment(start)
	case '*':
		return s.scanBlockComment(start)
	default:
		s.advanceByte()
		return s.finish(start, KindError, "illegal character")
	}
}

func (s *Scanner) scanLineComment(start mark) Token {
	// Consume "//".
	s.advanceByte()
	s.advanceByte()
	var errMsg string
	for s.pos < len(s.src) {
		b := s.src[s.pos]
		if b == '\n' {
			// Line feed is not part of the line comment.
			break
		}
		if b == 0 && errMsg == "" {
			errMsg = "NUL character is not allowed in source"
		}
		// Advance one byte at a time so CRLF leaves '\n' for whitespace trivia
		// and invalid sequences remain intact inside the comment text.
		s.advanceByte()
	}
	return s.finish(start, KindLineComment, errMsg)
}

func (s *Scanner) scanBlockComment(start mark) Token {
	// Consume "/*".
	s.advanceByte()
	s.advanceByte()
	var errMsg string
	closed := false
	for s.pos < len(s.src) {
		b := s.src[s.pos]
		if b == 0 && errMsg == "" {
			errMsg = "NUL character is not allowed in source"
		}
		if b == '*' && s.pos+1 < len(s.src) && s.src[s.pos+1] == '/' {
			s.advanceByte()
			s.advanceByte()
			closed = true
			break
		}
		s.advanceByte()
	}
	if !closed && errMsg == "" {
		errMsg = "unterminated block comment"
	}
	return s.finish(start, KindBlockComment, errMsg)
}

func (s *Scanner) scanString(start mark) Token {
	s.advanceByte() // opening quote
	var errMsg string
	errSpan := Span{Start: start.pos, End: start.pos}
	closed := false
	for s.pos < len(s.src) {
		b := s.src[s.pos]
		if b == 0 {
			if errMsg == "" {
				errMsg = "NUL character is not allowed in source"
				errSpan = Span{Start: s.pos, End: s.pos + 1}
			}
			s.advanceByte()
			continue
		}
		if b == '\\' {
			escapeStart := s.pos
			s.advanceByte()
			if s.pos >= len(s.src) {
				if errMsg == "" {
					errMsg = "truncated escape sequence"
					errSpan = Span{Start: escapeStart, End: s.pos}
				}
				break
			}
			if msg, span := s.consumeEscapeBody(); msg != "" && errMsg == "" {
				errMsg = msg
				errSpan = span
			}
			continue
		}
		if b == '"' {
			s.advanceByte()
			closed = true
			break
		}
		if b < 0x20 {
			if errMsg == "" {
				errMsg = "unescaped control character in string literal"
				errSpan = Span{Start: s.pos, End: s.pos + 1}
			}
			s.advanceByte()
			continue
		}
		if b < 0x80 {
			s.advanceByte()
			continue
		}
		// Multi-byte UTF-8 inside the string.
		r, size := utf8.DecodeRune(s.src[s.pos:])
		if r == utf8.RuneError && size == 1 {
			if errMsg == "" {
				errMsg = "invalid UTF-8 in string literal"
				errSpan = Span{Start: s.pos, End: s.pos + 1}
			}
			s.advanceByte()
			continue
		}
		s.advanceRune(size)
	}
	if !closed && errMsg == "" {
		errMsg = "unterminated string literal"
		errSpan = Span{Start: s.pos, End: s.pos}
	}
	return s.finishWithErrorSpan(start, KindString, errMsg, errSpan)
}

// consumeEscapeBody advances past the body of a backslash escape that has
// already consumed the '\\'. Returns a non-empty message on the first problem
// found in this escape; the surrounding string scan keeps the raw bytes.
func (s *Scanner) consumeEscapeBody() (string, Span) {
	if s.pos >= len(s.src) {
		return "truncated escape sequence", Span{Start: s.pos, End: s.pos}
	}
	b := s.src[s.pos]
	switch b {
	case '"', '\\', '/', 'b', 'f', 'n', 'r', 't':
		s.advanceByte()
		return "", Span{}
	case 'x':
		s.advanceByte()
		return s.consumeHexDigits(2, s.pos-2)
	case 'u':
		s.advanceByte()
		return s.consumeHexDigits(4, s.pos-2)
	case 'U':
		s.advanceByte()
		return s.consumeHexDigits(8, s.pos-2)
	default:
		// Retain the unknown escape byte so reconstruction stays exact.
		start := s.pos - 1
		s.advanceByte()
		return "unknown escape sequence", Span{Start: start, End: s.pos}
	}
}

func (s *Scanner) consumeHexDigits(n, escapeStart int) (string, Span) {
	if s.pos+n > len(s.src) {
		// Consume whatever remains so bytes are not lost.
		for s.pos < len(s.src) {
			s.advanceByte()
		}
		return "truncated numeric escape", Span{Start: s.pos, End: s.pos}
	}
	value := uint32(0)
	for i := 0; i < n; i++ {
		h := s.src[s.pos]
		var d uint32
		switch {
		case h >= '0' && h <= '9':
			d = uint32(h - '0')
		case h >= 'a' && h <= 'f':
			d = uint32(h-'a') + 10
		case h >= 'A' && h <= 'F':
			d = uint32(h-'A') + 10
		default:
			// Keep scanning the claimed digit count for extent stability.
			invalid := s.pos
			for j := i; j < n && s.pos < len(s.src); j++ {
				s.advanceByte()
			}
			return "invalid numeric escape", Span{Start: invalid, End: invalid + 1}
		}
		value = value<<4 | d
		s.advanceByte()
	}
	if value > utf8.MaxRune || (value >= 0xD800 && value <= 0xDFFF) {
		return "numeric escape is not a Unicode scalar value", Span{Start: escapeStart, End: s.pos}
	}
	return "", Span{}
}

func (s *Scanner) scanNumber(start mark) Token {
	// Greedy extent until a number boundary. Validity is not classified here.
	if s.src[s.pos] == '-' {
		s.advanceByte()
	}
	for s.pos < len(s.src) && !isNumberBoundary(s.src[s.pos]) {
		s.advanceByte()
	}
	return s.finish(start, KindNumber, "")
}

func (s *Scanner) scanIdent(start mark) Token {
	s.advanceByte()
	for s.pos < len(s.src) && isIdentContinue(s.src[s.pos]) {
		s.advanceByte()
	}
	text := string(s.src[start.pos:s.pos])
	kind := lookupKeyword(text)
	return s.finish(start, kind, "")
}

func (s *Scanner) scanPunct(start mark, b byte) Token {
	s.advanceByte()
	var kind Kind
	switch b {
	case '=':
		kind = KindAssign
	case ':':
		kind = KindColon
	case '!':
		kind = KindBang
	case '|':
		kind = KindPipe
	case '<':
		kind = KindLT
	case '>':
		kind = KindGT
	case ',':
		kind = KindComma
	case ';':
		kind = KindSemicolon
	case '{':
		kind = KindLBrace
	case '}':
		kind = KindRBrace
	case '[':
		kind = KindLBrack
	case ']':
		kind = KindRBrack
	default:
		return s.finish(start, KindError, "illegal character")
	}
	return s.finish(start, kind, "")
}

func (s *Scanner) scanNonASCII(start mark) Token {
	r, size := utf8.DecodeRune(s.src[s.pos:])
	if r == utf8.RuneError && size == 1 {
		s.advanceByte()
		return s.finish(start, KindError, "invalid UTF-8")
	}
	s.advanceRune(size)
	return s.finish(start, KindError, "non-ASCII identifier character")
}

func (s *Scanner) scanSingleError(start mark, msg string) Token {
	s.advanceByte()
	return s.finish(start, KindError, msg)
}

func (s *Scanner) advanceByte() {
	if s.pos >= len(s.src) {
		return
	}
	b := s.src[s.pos]
	s.pos++
	if b == '\n' {
		s.line++
		s.column = 1
		return
	}
	// CR does not by itself end a line; CRLF is two bytes where only LF bumps
	// the line counter, matching the source-position convention.
	s.column++
}

func (s *Scanner) advanceRune(size int) {
	if size <= 1 {
		s.advanceByte()
		return
	}
	// Multi-byte UTF-8 scalar: one column unit, size bytes.
	s.pos += size
	s.column++
}

func isASCIIDigit(b byte) bool { return b >= '0' && b <= '9' }

func isIdentStart(b byte) bool {
	return (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || b == '_'
}

func isIdentContinue(b byte) bool {
	return isIdentStart(b) || isASCIIDigit(b)
}

func isPunctByte(b byte) bool {
	switch b {
	case '=', ':', '!', '|', '<', '>', ',', ';', '{', '}', '[', ']':
		return true
	default:
		return false
	}
}

func isNumberBoundary(b byte) bool {
	switch b {
	case ' ', '\t', '\r', '\n',
		'=', ':', ',', ';', '{', '}', '[', ']',
		'!', '|', '<', '>', '"', '/':
		return true
	default:
		// Also treat ASCII letters and underscore-adjacent forms as continuing
		// the greedy number lexeme. Non-boundary stops
		// only on the listed delimiters and on bytes that start other tokens.
		// NUL and high bytes stop the number so they remain separate records.
		if b == 0 || b >= 0x80 {
			return true
		}
		return false
	}
}
