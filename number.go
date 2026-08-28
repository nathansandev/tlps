package tlps

import (
	"math/big"
	"strconv"
	"strings"
)

// Number preserves the exact source spelling of a TLPS number when decoding
// into an interface or a generic map.
type Number string

// String returns the original number spelling.
func (n Number) String() string { return string(n) }

// Int64 parses an integer number without a floating-point intermediary.
func (n Number) Int64() (int64, error) {
	rat, err := numberRat(string(n))
	if err != nil || !rat.IsInt() || !rat.Num().IsInt64() {
		return 0, strconv.ErrRange
	}
	return rat.Num().Int64(), nil
}

// Uint64 parses a non-negative integer without a floating-point intermediary.
func (n Number) Uint64() (uint64, error) {
	rat, err := numberRat(string(n))
	if err != nil || !rat.IsInt() || rat.Num().Sign() < 0 || !rat.Num().IsUint64() {
		return 0, strconv.ErrRange
	}
	return rat.Num().Uint64(), nil
}

// Float64 parses the number as a float64.
func (n Number) Float64() (float64, error) {
	if !validNumberLexeme(string(n)) {
		return 0, strconv.ErrSyntax
	}
	return strconv.ParseFloat(strings.ReplaceAll(string(n), "_", ""), 64)
}

func numberRat(s string) (*big.Rat, error) {
	if !validNumberLexeme(s) {
		return nil, strconv.ErrSyntax
	}
	negative := strings.HasPrefix(s, "-")
	if negative {
		s = s[1:]
	}
	exponent := 0
	if i := strings.IndexAny(s, "eE"); i >= 0 {
		parsed, err := strconv.Atoi(strings.ReplaceAll(s[i+1:], "_", ""))
		if err != nil {
			return nil, err
		}
		exponent = parsed
		s = s[:i]
	}
	fracDigits := 0
	if i := strings.IndexByte(s, '.'); i >= 0 {
		fracDigits = len(strings.ReplaceAll(s[i+1:], "_", ""))
		s = s[:i] + s[i+1:]
	}
	s = strings.ReplaceAll(s, "_", "")
	numerator := new(big.Int)
	if _, ok := numerator.SetString(s, 10); !ok {
		return nil, strconv.ErrSyntax
	}
	if numerator.Sign() == 0 {
		return new(big.Rat), nil
	}
	if negative {
		numerator.Neg(numerator)
	}
	if exponent > fracDigits+10000 || exponent < fracDigits-10000 {
		return nil, strconv.ErrRange
	}
	scale := fracDigits - exponent
	if scale >= 0 {
		denominator := new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(scale)), nil)
		return new(big.Rat).SetFrac(numerator, denominator), nil
	}
	numerator.Mul(numerator, new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(-scale)), nil))
	return new(big.Rat).SetInt(numerator), nil
}

// validNumberLexeme accepts the complete TLPS decimal number grammar:
// -digits[.digits][e[+-]digits], with underscores only between digits.
func validNumberLexeme(s string) bool {
	if s == "" {
		return false
	}
	i := 0
	if s[i] == '-' {
		i++
		if i == len(s) {
			return false
		}
	}
	if !consumeDigits(s, &i) {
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
	previousDigit := false
	for *i < len(s) {
		ch := s[*i]
		if ch >= '0' && ch <= '9' {
			previousDigit = true
			(*i)++
			continue
		}
		if ch == '_' && previousDigit && *i+1 < len(s) && s[*i+1] >= '0' && s[*i+1] <= '9' {
			previousDigit = false
			(*i)++
			continue
		}
		break
	}
	return *i > start && previousDigit
}
