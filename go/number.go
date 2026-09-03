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

// Equal compares mathematical values and deliberately ignores source
// spelling, separators, exponent case, and signed zero.
func (n Number) Equal(other Number) bool {
	a, errA := numberRat(string(n))
	b, errB := numberRat(string(other))
	return errA == nil && errB == nil && a.Cmp(b) == 0
}

// IsIntegral reports whether the exact value has no fractional component.
func (n Number) IsIntegral() bool {
	r, err := numberRat(string(n))
	return err == nil && r.IsInt()
}

// Rational returns a copy of the exact mathematical value.
func (n Number) Rational() (*big.Rat, error) {
	r, err := numberRat(string(n))
	if err != nil {
		return nil, err
	}
	return new(big.Rat).Set(r), nil
}

// Canonical returns a normalized base-10 spelling of the exact value.
func (n Number) Canonical() (string, error) {
	r, err := numberRat(string(n))
	if err != nil {
		return "", err
	}
	if r.Sign() == 0 {
		return "0", nil
	}
	den := new(big.Int).Set(r.Denom())
	two, five := 0, 0
	for new(big.Int).Mod(den, big.NewInt(2)).Sign() == 0 {
		den.Quo(den, big.NewInt(2))
		two++
	}
	for new(big.Int).Mod(den, big.NewInt(5)).Sign() == 0 {
		den.Quo(den, big.NewInt(5))
		five++
	}
	if den.Cmp(big.NewInt(1)) != 0 {
		return "", strconv.ErrRange
	}
	// Scale the numerator to an integer decimal. The denominator of a TLPS
	// decimal is always a power of ten, so this multiplication is exact.
	numerator := new(big.Int).Set(r.Num())
	scale := two
	if five > scale {
		scale = five
	}
	for i := two; i < scale; i++ {
		numerator.Mul(numerator, big.NewInt(2))
	}
	for i := five; i < scale; i++ {
		numerator.Mul(numerator, big.NewInt(5))
	}
	negative := numerator.Sign() < 0
	digits := numerator.Abs(numerator).String()
	if scale == 0 {
		if negative {
			return "-" + digits, nil
		}
		return digits, nil
	}
	if len(digits) <= scale {
		digits = strings.Repeat("0", scale-len(digits)+1) + digits
	}
	point := len(digits) - scale
	result := digits[:point] + "." + digits[point:]
	result = strings.TrimRight(strings.TrimRight(result, "0"), ".")
	if negative {
		result = "-" + result
	}
	return result, nil
}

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

// Float32 converts using the host implementation's IEEE binary32 round-to-
// nearest, ties-to-even conversion.
func (n Number) Float32() (float32, error) {
	if !validNumberLexeme(string(n)) {
		return 0, strconv.ErrSyntax
	}
	v, err := strconv.ParseFloat(strings.ReplaceAll(string(n), "_", ""), 32)
	return float32(v), err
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
