// Package token defines token types for the .tlps lexer.
package token

import "fmt"

// TokenType represents the type of a lexical token.
type TokenType int

const (
	ILLEGAL TokenType = iota
	EOF

	// Identifiers and literals
	IDENT   // main, rocket, user_count
	STRING  // "value"
	NUMBER  // 123, 1.23, 1e10
	BOOLEAN // true, false
	NULL    // null

	// Operators and delimiters
	ASSIGN    // =
	COLON     // :
	BANG      // !
	PIPE      // |
	LT        // <
	GT        // >
	COMMA     // ,
	SEMICOLON // ;

	LBRACE // {
	RBRACE // }
	LBRACK // [
	RBRACK // ]

	// Keywords
	CONST   // const
	STRUCT  // struct
	TYPE    // type
	ENUM    // enum
	DEFAULT // default
)

// Token represents a lexical token with its type, literal value, and position.
type Token struct {
	Type     TokenType
	Literal  string
	Position Position
	// End is the position immediately after the token. It makes the token
	// span half-open, so End.Offset is suitable for slicing the original
	// UTF-8 source. End is zero only for tokens constructed by callers.
	End Position
}

// Position represents a line:column location in source text.
type Position struct {
	Line   int
	Column int
	Offset int // byte offset of the first character in the UTF-8 source
}

// ByteOffset returns the UTF-8 byte offset represented by the position.
func (p Position) ByteOffset() int { return p.Offset }

// String returns a human-readable representation of the position.
func (p Position) String() string {
	return fmt.Sprintf("%d:%d", p.Line, p.Column)
}

// String returns a human-readable name for the token type.
func (tt TokenType) String() string {
	switch tt {
	case ILLEGAL:
		return "ILLEGAL"
	case EOF:
		return "EOF"
	case IDENT:
		return "IDENT"
	case STRING:
		return "STRING"
	case NUMBER:
		return "NUMBER"
	case BOOLEAN:
		return "BOOLEAN"
	case NULL:
		return "NULL"
	case ASSIGN:
		return "="
	case COLON:
		return ":"
	case BANG:
		return "!"
	case PIPE:
		return "|"
	case LT:
		return "<"
	case GT:
		return ">"
	case COMMA:
		return ","
	case SEMICOLON:
		return ";"
	case LBRACE:
		return "{"
	case RBRACE:
		return "}"
	case LBRACK:
		return "["
	case RBRACK:
		return "]"
	case CONST:
		return "CONST"
	case STRUCT:
		return "STRUCT"
	case TYPE:
		return "TYPE"
	case ENUM:
		return "ENUM"
	case DEFAULT:
		return "DEFAULT"
	default:
		return "UNKNOWN"
	}
}

var keywords = map[string]TokenType{
	"const":   CONST,
	"struct":  STRUCT,
	"type":    TYPE,
	"enum":    ENUM,
	"default": DEFAULT,
	"true":    BOOLEAN,
	"false":   BOOLEAN,
	"null":    NULL,
}

// LookupIdent checks if an identifier is a keyword.
// Returns the keyword token type if it is, otherwise IDENT.
func LookupIdent(ident string) TokenType {
	if tok, ok := keywords[ident]; ok {
		return tok
	}
	return IDENT
}
