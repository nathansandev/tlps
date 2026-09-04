// Package lexer implements a hand-written scanner for .tlps files.
package lexer

import (
	"strconv"
	"strings"
	"unicode/utf8"

	"github.com/nathansandev/tlps/go/token"
)

// Lexer scans .tlps source text and produces tokens.
type Lexer struct {
	input       []rune
	byteOffsets []int
	pos         int
	ch          rune
	atEOF       bool
	line        int
	column      int
	err         string
	errPos      token.Position
	errSeen     bool
}

// New creates a lexer for input. Source is checked before conversion to runes,
// because converting invalid UTF-8 to []rune would silently replace bytes.
func New(input string) *Lexer {
	runes := []rune(input)
	byteOffsets := make([]int, 0, len(runes)+1)
	for offset := range input {
		byteOffsets = append(byteOffsets, offset)
	}
	byteOffsets = append(byteOffsets, len(input))
	l := &Lexer{input: runes, byteOffsets: byteOffsets, line: 1}
	if !utf8.ValidString(input) {
		for i := 0; i < len(input); {
			r, size := utf8.DecodeRuneInString(input[i:])
			if r == utf8.RuneError && size == 1 {
				l.err = "invalid UTF-8"
				l.errPos = invalidPosition(input, i)
				break
			}
			i += size
		}
	}
	if l.err == "" && len(input) >= 3 && input[0] == '\xef' && input[1] == '\xbb' && input[2] == '\xbf' {
		l.err = "UTF-8 byte order mark is not allowed"
		l.errPos = token.Position{Line: 1, Column: 1, Offset: 0}
	}
	l.readChar()
	return l
}

func invalidPosition(input string, offset int) token.Position {
	pos := token.Position{Line: 1, Column: 1, Offset: offset}
	for i := 0; i < offset; {
		r, size := utf8.DecodeRuneInString(input[i:])
		if r == '\r' {
			if i+size < offset && input[i+size] == '\n' {
				i += size + 1
			} else {
				i += size
			}
			pos.Line++
			pos.Column = 1
			continue
		}
		if r == '\n' {
			i += size
			pos.Line++
			pos.Column = 1
			continue
		}
		i += size
		pos.Column++
	}
	return pos
}

// NextToken returns the next token from the input.
func (l *Lexer) NextToken() token.Token {
	l.skipWhitespace()
	l.skipComment()
	if l.err != "" && !l.errSeen {
		l.errSeen = true
		return token.Token{Type: token.ILLEGAL, Literal: l.err, Position: l.errPos, End: l.errEndPosition()}
	}

	pos := l.position()
	var tok token.Token
	switch l.ch {
	case 0:
		if l.atEOF {
			tok = token.Token{Type: token.EOF, Position: pos}
		} else {
			// A literal U+0000 in source is an illegal character, never EOF.
			// Treating it as EOF would silently truncate the input.
			l.setError(pos, "NUL character is not allowed in source")
			tok = token.Token{Type: token.ILLEGAL, Literal: l.err, Position: pos}
			l.errSeen = true
		}
	case '=':
		tok = newToken(token.ASSIGN, l.ch, pos)
	case ':':
		tok = newToken(token.COLON, l.ch, pos)
	case '!':
		tok = newToken(token.BANG, l.ch, pos)
	case '|':
		tok = newToken(token.PIPE, l.ch, pos)
	case '<':
		tok = newToken(token.LT, l.ch, pos)
	case '>':
		tok = newToken(token.GT, l.ch, pos)
	case ',':
		tok = newToken(token.COMMA, l.ch, pos)
	case ';':
		tok = newToken(token.SEMICOLON, l.ch, pos)
	case '{':
		tok = newToken(token.LBRACE, l.ch, pos)
	case '}':
		tok = newToken(token.RBRACE, l.ch, pos)
	case '[':
		tok = newToken(token.LBRACK, l.ch, pos)
	case ']':
		tok = newToken(token.RBRACK, l.ch, pos)
	case '"':
		tok.Type = token.STRING
		tok.Literal = l.readString(pos)
		tok.Position = pos
		if l.err != "" {
			tok.Type = token.ILLEGAL
			tok.Literal = l.err
			l.errSeen = true
		}
	case '-':
		if isDigit(l.peekChar()) {
			tok.Type = token.NUMBER
			tok.Literal = l.readNumber(pos)
			tok.Position = pos
			if l.err != "" {
				tok.Type = token.ILLEGAL
				tok.Literal = l.err
				l.errSeen = true
			}
			return l.finishToken(tok)
		}
		tok = newToken(token.ILLEGAL, l.ch, pos)
	default:
		if isLetter(l.ch) {
			literal := l.readIdentifier()
			tok = token.Token{Type: token.LookupIdent(literal), Literal: literal, Position: pos}
			return l.finishToken(tok)
		}
		if isDigit(l.ch) {
			tok.Type = token.NUMBER
			tok.Literal = l.readNumber(pos)
			tok.Position = pos
			if l.err != "" {
				tok.Type = token.ILLEGAL
				tok.Literal = l.err
				l.errSeen = true
			}
			return l.finishToken(tok)
		}
		if l.ch >= utf8.RuneSelf {
			l.setError(pos, "non-ASCII identifier character")
			tok = token.Token{Type: token.ILLEGAL, Literal: l.err, Position: pos}
			l.errSeen = true
			l.readChar()
			return l.finishToken(tok)
		}
		tok = newToken(token.ILLEGAL, l.ch, pos)
	}
	l.readChar()
	return l.finishToken(tok)
}

// Position returns the current lexer position.
func (l *Lexer) Position() token.Position { return l.position() }

// Err reports the first lexical error and its source position.
func (l *Lexer) Err() (token.Position, string) { return l.errPos, l.err }

func (l *Lexer) position() token.Position {
	index := l.pos - 1
	if index < 0 {
		index = 0
	}
	if index > len(l.input) {
		index = len(l.input)
	}
	column := l.column
	if l.atEOF {
		column++
		if column < 1 {
			column = 1
		}
	}
	return token.Position{Line: l.line, Column: column, Offset: l.byteOffset(index)}
}

func (l *Lexer) byteOffset(runeIndex int) int {
	if runeIndex < 0 {
		return 0
	}
	if runeIndex >= len(l.byteOffsets) {
		return l.byteOffsets[len(l.byteOffsets)-1]
	}
	return l.byteOffsets[runeIndex]
}

func (l *Lexer) endPosition() token.Position { return l.position() }

func (l *Lexer) errEndPosition() token.Position {
	end := l.errPos
	if end.Offset < len(l.byteOffsets)-1 {
		end.Offset++
		end.Column++
	}
	return end
}

func (l *Lexer) finishToken(tok token.Token) token.Token {
	if tok.End == (token.Position{}) {
		tok.End = l.endPosition()
	}
	return tok
}

func (l *Lexer) readChar() {
	if l.ch == '\n' && !l.atEOF {
		l.line++
		l.column = 0
	}
	if l.pos >= len(l.input) {
		l.ch = 0
		l.atEOF = true
	} else {
		l.ch = l.input[l.pos]
		l.atEOF = false
		l.column++
	}
	l.pos++
}

func (l *Lexer) peekChar() rune {
	if l.pos >= len(l.input) {
		return 0
	}
	return l.input[l.pos]
}

func (l *Lexer) readIdentifier() string {
	start := l.pos - 1
	for isLetter(l.ch) || isDigit(l.ch) {
		l.readChar()
	}
	return string(l.input[start : l.pos-1])
}

func (l *Lexer) readString(start token.Position) string {
	begin := l.pos
	escaped := false
	for {
		l.readChar()
		if l.atEOF {
			l.setError(start, "unterminated string literal")
			return string(l.input[begin:])
		}
		if l.ch == '\\' && !escaped {
			escaped = true
			continue
		}
		if l.ch == '"' && !escaped {
			decoded, message := decodeString(string(l.input[begin : l.pos-1]))
			if message != "" {
				l.setError(start, message)
				return ""
			}
			return decoded
		}
		escaped = false
	}
}

func (l *Lexer) readNumber(startPos token.Position) string {
	startRune := l.pos - 1
	for !l.atEOF && !isNumberBoundary(l.ch) {
		l.readChar()
	}
	literal := string(l.input[startRune : l.pos-1])
	if !validNumber(literal) {
		l.setError(startPos, "invalid number literal "+strconv.Quote(literal))
	}
	return literal
}

func isNumberBoundary(ch rune) bool {
	switch ch {
	case 0, ' ', '\t', '\r', '\n', '=', ':', ',', ';', '{', '}', '[', ']', '!', '|', '<', '>', '"', '/':
		return true
	default:
		return false
	}
}

func validNumber(s string) bool {
	if s == "" {
		return false
	}
	i := 0
	if s[0] == '-' {
		i++
	}
	if i == len(s) || !consumeDigits(s, &i) {
		return false
	}
	if i < len(s) && s[i] == '.' {
		i++
		if !consumeDigits(s, &i) {
			return false
		}
	}
	if i < len(s) && (s[i] == 'e' || s[i] == 'E') {
		i++
		if i < len(s) && (s[i] == '+' || s[i] == '-') {
			i++
		}
		if !consumeDigits(s, &i) {
			return false
		}
	}
	return i == len(s)
}

func consumeDigits(s string, i *int) bool {
	start := *i
	lastDigit := false
	for *i < len(s) {
		c := s[*i]
		if c >= '0' && c <= '9' {
			lastDigit = true
			(*i)++
			continue
		}
		if c == '_' && lastDigit && *i+1 < len(s) && s[*i+1] >= '0' && s[*i+1] <= '9' {
			lastDigit = false
			(*i)++
			continue
		}
		break
	}
	return *i > start && lastDigit
}

func (l *Lexer) skipWhitespace() {
	for !l.atEOF && (l.ch == ' ' || l.ch == '\t' || l.ch == '\n' || l.ch == '\r') {
		l.readChar()
	}
}

func (l *Lexer) skipComment() {
	for {
		if l.ch != '/' || l.pos >= len(l.input) {
			return
		}
		next := l.input[l.pos]
		if next == '/' {
			for l.ch != '\n' && !l.atEOF {
				if l.ch == 0 {
					l.setError(l.position(), "NUL character is not allowed in source")
				}
				l.readChar()
			}
			l.skipWhitespace()
			continue
		}
		if next != '*' {
			return
		}
		commentPos := l.position()
		l.readChar()
		l.readChar()
		closed := false
		for !l.atEOF {
			if l.ch == 0 {
				l.setError(l.position(), "NUL character is not allowed in source")
			}
			if l.ch == '*' && l.pos < len(l.input) && l.input[l.pos] == '/' {
				l.readChar()
				l.readChar()
				closed = true
				break
			}
			l.readChar()
		}
		if !closed {
			l.setError(commentPos, "unterminated block comment")
			return
		}
		l.skipWhitespace()
	}
}

func (l *Lexer) setError(pos token.Position, message string) {
	if l.err == "" {
		l.err, l.errPos = message, pos
	}
}

func newToken(tokenType token.TokenType, ch rune, pos token.Position) token.Token {
	return token.Token{Type: tokenType, Literal: string(ch), Position: pos}
}

func isLetter(ch rune) bool {
	return ('a' <= ch && ch <= 'z') || ('A' <= ch && ch <= 'Z') || ch == '_'
}

func isDigit(ch rune) bool { return '0' <= ch && ch <= '9' }

func decodeString(s string) (string, string) {
	var out strings.Builder
	for i := 0; i < len(s); i++ {
		if s[i] != '\\' {
			if s[i] < 0x20 {
				return "", "unescaped control character in string literal"
			}
			r, size := utf8.DecodeRuneInString(s[i:])
			if r == utf8.RuneError && size == 1 {
				return "", "invalid UTF-8 in string literal"
			}
			out.WriteRune(r)
			i += size - 1
			continue
		}
		i++
		if i >= len(s) {
			return "", "truncated escape sequence"
		}
		switch s[i] {
		case '"', '\\', '/', 'b', 'f', 'n', 'r', 't':
			chars := map[byte]rune{'"': '"', '\\': '\\', '/': '/', 'b': '\b', 'f': '\f', 'n': '\n', 'r': '\r', 't': '\t'}
			out.WriteRune(chars[s[i]])
		case 'x', 'u', 'U':
			digits := 2
			if s[i] == 'u' {
				digits = 4
			} else if s[i] == 'U' {
				digits = 8
			}
			if i+digits >= len(s) {
				return "", "truncated numeric escape"
			}
			value, err := strconv.ParseUint(s[i+1:i+1+digits], 16, 32)
			if err != nil {
				return "", "invalid numeric escape"
			}
			r := rune(value)
			if r > utf8.MaxRune || r >= 0xD800 && r <= 0xDFFF {
				return "", "numeric escape is not a Unicode scalar value"
			}
			out.WriteRune(r)
			i += digits
		default:
			return "", "unknown escape sequence"
		}
	}
	return out.String(), ""
}
