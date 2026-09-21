package ast

import (
	"strconv"
	"strings"
	"unicode/utf8"
)

// cookStringLiteral decodes a raw string lexeme (including surrounding quotes
// when present) according to TLPS escape rules. The raw spelling is never
// modified by the caller; this function only produces the cooked value and an
// optional error message.
//
// When the lexeme is unterminated, the interior after the opening quote is
// still decoded and "unterminated string literal" is reported if no other
// escape error occurs first.
func cookStringLiteral(raw string) (cooked string, errMsg string) {
	cooked, errMsg, _, _ = cookStringLiteralWithOffset(raw)
	return cooked, errMsg
}

func cookStringLiteralWithOffset(raw string) (cooked string, errMsg string, errOffset int, hasOffset bool) {
	if raw == "" {
		return "", "empty string lexeme", 0, true
	}
	if raw[0] != '"' {
		return "", "string lexeme missing opening quote", 0, true
	}

	interior := raw[1:]
	terminated := false
	if len(interior) > 0 && interior[len(interior)-1] == '"' {
		// Scanner includes the closing quote only when the literal terminated
		// on an unescaped '"'. An escaped quote cannot be the final byte of a
		// terminated lexeme without a following closer, so stripping one
		// trailing quote is safe for scanner-produced text.
		interior = interior[:len(interior)-1]
		terminated = true
	}

	var interiorOffset int
	cooked, errMsg, interiorOffset, hasOffset = decodeStringInteriorWithOffset(interior)
	if errMsg != "" {
		return cooked, errMsg, interiorOffset + 1, hasOffset
	}
	if !terminated {
		return cooked, "unterminated string literal", len(raw), true
	}
	return cooked, "", 0, false
}

// decodeStringInterior applies TLPS escape rules to the bytes between the
// opening and closing quotes. On error it returns any content decoded so far
// and a diagnostic message matching the language specification wording.
func decodeStringInterior(s string) (string, string) {
	cooked, errMsg, _, _ := decodeStringInteriorWithOffset(s)
	return cooked, errMsg
}

func decodeStringInteriorWithOffset(s string) (string, string, int, bool) {
	var out strings.Builder
	out.Grow(len(s))
	for i := 0; i < len(s); i++ {
		if s[i] != '\\' {
			if s[i] < 0x20 {
				return out.String(), "unescaped control character in string literal", i, true
			}
			r, size := utf8.DecodeRuneInString(s[i:])
			if r == utf8.RuneError && size == 1 {
				return out.String(), "invalid UTF-8 in string literal", i, true
			}
			out.WriteRune(r)
			i += size - 1
			continue
		}
		i++
		if i >= len(s) {
			return out.String(), "truncated escape sequence", i - 1, true
		}
		switch s[i] {
		case '"':
			out.WriteByte('"')
		case '\\':
			out.WriteByte('\\')
		case '/':
			out.WriteByte('/')
		case 'b':
			out.WriteByte('\b')
		case 'f':
			out.WriteByte('\f')
		case 'n':
			out.WriteByte('\n')
		case 'r':
			out.WriteByte('\r')
		case 't':
			out.WriteByte('\t')
		case 'x', 'u', 'U':
			digits := 2
			if s[i] == 'u' {
				digits = 4
			} else if s[i] == 'U' {
				digits = 8
			}
			if i+digits >= len(s) {
				return out.String(), "truncated numeric escape", len(s), true
			}
			hex := s[i+1 : i+1+digits]
			value, err := strconv.ParseUint(hex, 16, 32)
			if err != nil {
				invalid := i + 1
				for offset := 0; offset < len(hex); offset++ {
					if !isHexDigit(hex[offset]) {
						invalid = i + 1 + offset
						break
					}
				}
				return out.String(), "invalid numeric escape", invalid, true
			}
			r := rune(value)
			if r > utf8.MaxRune || (r >= 0xD800 && r <= 0xDFFF) {
				return out.String(), "numeric escape is not a Unicode scalar value", i - 1, true
			}
			out.WriteRune(r)
			i += digits
		default:
			return out.String(), "unknown escape sequence", i - 1, true
		}
	}
	return out.String(), "", 0, false
}

func isHexDigit(b byte) bool {
	return (b >= '0' && b <= '9') || (b >= 'a' && b <= 'f') || (b >= 'A' && b <= 'F')
}
