package lexer

// Kind classifies one lossless token or trivia element.
// Keyword and boolean/null kinds are assigned from raw identifier text only;
// string cooking and number classification are not performed here.
type Kind uint16

const (
	// KindEOF is a zero-width marker at the end of the source.
	KindEOF Kind = iota

	// KindError retains unexpected or rejected source bytes (invalid UTF-8,
	// BOM, NUL, illegal characters, and similar) without dropping them.
	KindError

	// Trivia kinds. Text holds the exact source bytes, including LF versus CRLF.
	KindWhitespace
	KindLineComment
	KindBlockComment

	// Identifiers and literals. KindString and KindNumber keep raw spellings.
	KindIdent
	KindString
	KindNumber
	KindBoolean
	KindNull

	// Keywords (classified from identifier text).
	KindConst
	KindStruct
	KindType
	KindEnum
	KindDefault

	// Punctuation.
	KindAssign
	KindColon
	KindBang
	KindPipe
	KindLT
	KindGT
	KindComma
	KindSemicolon
	KindLBrace
	KindRBrace
	KindLBrack
	KindRBrack
)

// String returns a stable name for the kind.
func (k Kind) String() string {
	switch k {
	case KindEOF:
		return "EOF"
	case KindError:
		return "ERROR"
	case KindWhitespace:
		return "WHITESPACE"
	case KindLineComment:
		return "LINE_COMMENT"
	case KindBlockComment:
		return "BLOCK_COMMENT"
	case KindIdent:
		return "IDENT"
	case KindString:
		return "STRING"
	case KindNumber:
		return "NUMBER"
	case KindBoolean:
		return "BOOLEAN"
	case KindNull:
		return "NULL"
	case KindConst:
		return "CONST"
	case KindStruct:
		return "STRUCT"
	case KindType:
		return "TYPE"
	case KindEnum:
		return "ENUM"
	case KindDefault:
		return "DEFAULT"
	case KindAssign:
		return "="
	case KindColon:
		return ":"
	case KindBang:
		return "!"
	case KindPipe:
		return "|"
	case KindLT:
		return "<"
	case KindGT:
		return ">"
	case KindComma:
		return ","
	case KindSemicolon:
		return ";"
	case KindLBrace:
		return "{"
	case KindRBrace:
		return "}"
	case KindLBrack:
		return "["
	case KindRBrack:
		return "]"
	default:
		return "UNKNOWN"
	}
}

// IsTrivia reports whether the kind is whitespace or a comment.
func (k Kind) IsTrivia() bool {
	return k == KindWhitespace || k == KindLineComment || k == KindBlockComment
}

// lookupKeyword maps raw identifier text to a keyword, boolean, or null kind.
// Unknown spellings return KindIdent.
func lookupKeyword(text string) Kind {
	switch text {
	case "const":
		return KindConst
	case "struct":
		return KindStruct
	case "type":
		return KindType
	case "enum":
		return KindEnum
	case "default":
		return KindDefault
	case "true", "false":
		return KindBoolean
	case "null":
		return KindNull
	default:
		return KindIdent
	}
}
