// Package lexer implements a hand-written scanner for .tlps files
// with full Unicode support.
package lexer

import (
	"strconv"

	"github.com/nathansandev/tlps/token"
)

// Lexer scans .tlps source text and produces tokens.
type Lexer struct {
	input   []rune
	pos     int
	ch      rune
	line    int
	column  int
	err     string
	errPos  token.Position
	errSeen bool
}

// New creates a new Lexer for the given input string.
func New(input string) *Lexer {
	l := &Lexer{
		input:  []rune(input),
		line:   1,
		column: 0,
	}
	l.readChar()
	return l
}

// NextToken returns the next token from the input.
func (l *Lexer) NextToken() token.Token {
	var tok token.Token

	l.skipWhitespace()
	l.skipComment()
	if l.err != "" && !l.errSeen {
		l.errSeen = true
		return token.Token{Type: token.ILLEGAL, Literal: l.err, Position: l.errPos}
	}

	pos := l.position()

	switch l.ch {
	case 0:
		tok.Literal = ""
		tok.Type = token.EOF
	case '=':
		tok = newToken(token.ASSIGN, l.ch, pos)
	case ':':
		tok = newToken(token.COLON, l.ch, pos)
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
		if l.err != "" {
			tok.Type = token.ILLEGAL
			tok.Literal = l.err
			l.errSeen = true
		}
		tok.Position = pos
	case '-':
		// Check if this is a negative number literal
		if peek := l.peekChar(); peek != 0 && isDigit(peek) {
			// This is a negative number - read it including the sign
			tok.Type = token.NUMBER
			tok.Literal = l.readNumber()
			tok.Position = pos
			return tok
		}
		// A minus sign is only valid as the prefix of a number.
		tok = newToken(token.ILLEGAL, l.ch, pos)
	default:
		if isLetter(l.ch) || isUnicode(l.ch) {
			ident := l.readIdentifier()
			tok.Type = token.LookupIdent(ident)
			tok.Literal = ident
			tok.Position = pos
			return tok
		} else if isDigit(l.ch) {
			tok.Type = token.NUMBER
			tok.Literal = l.readNumber()
			tok.Position = pos
			return tok
		} else {
			tok = newToken(token.ILLEGAL, l.ch, pos)
		}
	}

	l.readChar()
	return tok
}

// Position returns the current lexer position.
func (l *Lexer) Position() token.Position {
	return l.position()
}

// Err reports a lexical error and its source position, if one occurred.
func (l *Lexer) Err() (token.Position, string) {
	return l.errPos, l.err
}

func (l *Lexer) position() token.Position {
	return token.Position{
		Line:   l.line,
		Column: l.column,
		Offset: l.pos - 1,
	}
}

func (l *Lexer) readChar() {
	if l.ch == '\n' {
		l.line++
		l.column = 0
	}

	if l.pos >= len(l.input) {
		l.ch = 0
	} else {
		l.ch = l.input[l.pos]
		l.column++
	}
	l.pos++
}

// peekChar returns the next character without advancing the position.
// Returns 0 (nil rune) if at end of input.
func (l *Lexer) peekChar() rune {
	if l.pos >= len(l.input) {
		return 0
	}
	return l.input[l.pos]
}

func (l *Lexer) readIdentifier() string {
	pos := l.pos - 1
	for isLetter(l.ch) || isDigit(l.ch) || isUnicode(l.ch) {
		l.readChar()
	}
	return string(l.input[pos : l.pos-1])
}

func (l *Lexer) readString(start token.Position) string {
	pos := l.pos // position after opening quote
	terminated := false
	for {
		l.readChar()
		if l.ch == '"' {
			terminated = true
			break
		}
		if l.ch == 0 {
			break
		}
		// Handle escape sequences
		if l.ch == '\\' {
			l.readChar()
		}
	}
	end := l.pos - 1
	if !terminated {
		end = len(l.input)
	}
	if end < pos {
		end = pos
	}
	result := string(l.input[pos:end])
	if !terminated {
		l.setError(start, "unterminated string literal")
	}
	return unescapeString(result)
}

func (l *Lexer) readNumber() string {
	pos := l.pos - 1
	// If we're on a negative sign, consume it and continue
	if l.ch == '-' {
		l.readChar()
	}
	// Read integer part (underscores allowed between digits)
	for isDigit(l.ch) || l.ch == '_' {
		l.readChar()
	}
	// Read fractional part (underscores allowed between digits)
	if l.ch == '.' && l.pos < len(l.input) && (isDigit(l.input[l.pos]) || l.input[l.pos] == '_') {
		l.readChar() // consume '.'
		for isDigit(l.ch) || l.ch == '_' {
			l.readChar()
		}
	}
	// Read exponent part
	if (l.ch == 'e' || l.ch == 'E') && l.pos < len(l.input) {
		next := l.input[l.pos]
		if isDigit(next) || next == '+' || next == '-' {
			l.readChar() // consume 'e' or 'E'
			if l.ch == '+' || l.ch == '-' {
				l.readChar() // consume sign
			}
			for isDigit(l.ch) || l.ch == '_' {
				l.readChar()
			}
		}
	}
	result := string(l.input[pos : l.pos-1])
	return result
}

func (l *Lexer) skipWhitespace() {
	for l.ch == ' ' || l.ch == '\t' || l.ch == '\n' || l.ch == '\r' {
		l.readChar()
	}
}

// skipComment skips line and block comments.
func (l *Lexer) skipComment() {
	for {
		if l.ch == '/' && l.pos < len(l.input) {
			next := l.input[l.pos]
			if next == '/' {
				// Line comment: skip to end of line
				for l.ch != '\n' && l.ch != 0 {
					l.readChar()
				}
				l.skipWhitespace()
				continue
			}
			if next == '*' {
				commentPos := l.position()
				// Block comment: skip to closing */
				l.readChar() // consume '/'
				l.readChar() // consume '*'
				closed := false
				for l.ch != 0 {
					if l.ch == '*' && l.pos < len(l.input) && l.input[l.pos] == '/' {
						l.readChar() // consume '*'
						l.readChar() // consume '/'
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
				continue
			}
		}
		return
	}
}

func (l *Lexer) setError(pos token.Position, message string) {
	if l.err == "" {
		l.err = message
		l.errPos = pos
	}
}

func newToken(tokenType token.TokenType, ch rune, pos token.Position) token.Token {
	return token.Token{Type: tokenType, Literal: string(ch), Position: pos}
}

func isLetter(ch rune) bool {
	return ('a' <= ch && ch <= 'z') || ('A' <= ch && ch <= 'Z') || ch == '_'
}

func isDigit(ch rune) bool {
	return '0' <= ch && ch <= '9'
}

func isUnicode(ch rune) bool {
	// Allow non-ASCII characters as identifier characters (emoji, CJK, etc.)
	// but exclude Unicode digits to avoid ambiguity with number literals.
	return ch >= 0x80 && !isUnicodeDigit(ch)
}

// isUnicodeDigit checks if a rune is a Unicode decimal digit (Nd category).
func isUnicodeDigit(ch rune) bool {
	// Quick check for common Unicode digit ranges
	return (0x0660 <= ch && ch <= 0x0669) || // Arabic-Indic digits
		(0x06F0 <= ch && ch <= 0x06F9) || // Extended Arabic-Indic digits
		(0x07C0 <= ch && ch <= 0x07C9) || // NKo digits
		(0x0966 <= ch && ch <= 0x096F) || // Devanagari digits
		(0x09E6 <= ch && ch <= 0x09EF) || // Bengali digits
		(0x0A66 <= ch && ch <= 0x0A6F) || // Gurmukhi digits
		(0x0AE6 <= ch && ch <= 0x0AEF) || // Gujarati digits
		(0x0B66 <= ch && ch <= 0x0B6F) || // Oriya digits
		(0x0BE6 <= ch && ch <= 0x0BEF) || // Tamil digits
		(0x0C66 <= ch && ch <= 0x0C6F) || // Telugu digits
		(0x0CE6 <= ch && ch <= 0x0CEF) || // Kannada digits
		(0x0D66 <= ch && ch <= 0x0D6F) || // Malayalam digits
		(0x0DE6 <= ch && ch <= 0x0DEF) || // Sinhala digits
		(0x0E50 <= ch && ch <= 0x0E59) || // Thai digits
		(0x0ED0 <= ch && ch <= 0x0ED9) || // Lao digits
		(0x0F20 <= ch && ch <= 0x0F29) || // Tibetan digits
		(0x1040 <= ch && ch <= 0x1049) || // Myanmar digits
		(0x1090 <= ch && ch <= 0x1099) || // Myanmar Shan digits
		(0x17E0 <= ch && ch <= 0x17E9) || // Khmer digits
		(0x1810 <= ch && ch <= 0x1819) || // Mongolian digits
		(0x1946 <= ch && ch <= 0x194F) || // Limbu digits
		(0x19D0 <= ch && ch <= 0x19D9) || // New Tai Lue digits
		(0x1A80 <= ch && ch <= 0x1A89) || // Tai Tham Hora digits
		(0x1A90 <= ch && ch <= 0x1A99) || // Tai Tham Tham digits
		(0x1B50 <= ch && ch <= 0x1B59) || // Balinese digits
		(0x1BB0 <= ch && ch <= 0x1BB9) || // Sundanese digits
		(0x1C40 <= ch && ch <= 0x1C49) || // Lepcha digits
		(0x1C50 <= ch && ch <= 0x1C59) || // Ol Chiki digits
		(0xA620 <= ch && ch <= 0xA629) || // Vai digits
		(0xA8D0 <= ch && ch <= 0xA8D9) || // Saurashtra digits
		(0xA900 <= ch && ch <= 0xA909) || // Kayah Li digits
		(0xA9D0 <= ch && ch <= 0xA9D9) || // Javanese digits
		(0xAA50 <= ch && ch <= 0xAA59) || // Cham digits
		(0xABF0 <= ch && ch <= 0xABF9) || // Meetei Mayek digits
		(0xFF10 <= ch && ch <= 0xFF19) // Fullwidth digits
}

// unescapeString processes escape sequences in string literals.
// Supports: \n \t \r \\ \" \/ \xNN \uNNNN \UNNNNNNNN
func unescapeString(s string) string {
	result := make([]rune, 0, len(s))
	runes := []rune(s)
	for i := 0; i < len(runes); i++ {
		if runes[i] == '\\' && i+1 < len(runes) {
			i++
			switch runes[i] {
			case 'n':
				result = append(result, '\n')
			case 't':
				result = append(result, '\t')
			case 'r':
				result = append(result, '\r')
			case '\\':
				result = append(result, '\\')
			case '"':
				result = append(result, '"')
			case '/':
				result = append(result, '/')
			case 'x':
				// Hex escape: \xNN (exactly 2 hex digits)
				if i+2 < len(runes) {
					hex := string(runes[i+1 : i+3])
					if v, err := strconv.ParseInt(hex, 16, 32); err == nil {
						result = append(result, rune(v))
						i += 2
					} else {
						result = append(result, '\\', runes[i])
					}
				} else {
					result = append(result, '\\', runes[i])
				}
			case 'u':
				// Unicode escape: \uNNNN (exactly 4 hex digits)
				if i+4 < len(runes) {
					hex := string(runes[i+1 : i+5])
					if v, err := strconv.ParseInt(hex, 16, 32); err == nil {
						result = append(result, rune(v))
						i += 4
					} else {
						result = append(result, '\\', runes[i])
					}
				} else {
					result = append(result, '\\', runes[i])
				}
			case 'U':
				// Extended Unicode escape: \UNNNNNNNN (exactly 8 hex digits)
				if i+8 < len(runes) {
					hex := string(runes[i+1 : i+9])
					if v, err := strconv.ParseInt(hex, 16, 32); err == nil {
						result = append(result, rune(v))
						i += 8
					} else {
						result = append(result, '\\', runes[i])
					}
				} else {
					result = append(result, '\\', runes[i])
				}
			default:
				result = append(result, '\\', runes[i])
			}
		} else {
			result = append(result, runes[i])
		}
	}
	return string(result)
}
