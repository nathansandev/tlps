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

// decimalParts is a normalized decimal coefficient. The represented value is
// sign * digits * 10^(-scale). digits has no leading or trailing zeroes unless
// the value is zero. Keeping scale as a big.Int avoids expanding hostile
// exponents merely to compare or render a number.
type decimalParts struct {
	negative bool
	digits   string
	scale    *big.Int
}

// Equal compares mathematical values and deliberately ignores source
// spelling, separators, exponent case, and signed zero.
func (n Number) Equal(other Number) bool {
	a, errA := decimalPartsFor(string(n))
	b, errB := decimalPartsFor(string(other))
	if errA != nil || errB != nil {
		return false
	}
	if a.digits == "0" || b.digits == "0" {
		return a.digits == "0" && b.digits == "0"
	}
	return a.negative == b.negative && a.digits == b.digits && a.scale.Cmp(b.scale) == 0
}

// IsIntegral reports whether the exact value has no fractional component.
func (n Number) IsIntegral() bool {
	parts, err := decimalPartsFor(string(n))
	if err != nil || parts.digits == "0" {
		return err == nil
	}
	return parts.scale.Sign() <= 0
}

// Rational returns a copy of the exact mathematical value. Constructing a
// rational can require constructing a large power of ten, so the operation is
// bounded by the default number-work limits. Canonical rendering does not
// require this expansion and can still represent large exponents in scientific
// notation.
func (n Number) Rational() (*big.Rat, error) {
	parts, err := decimalPartsFor(string(n))
	if err != nil {
		return nil, err
	}
	return parts.rational(DefaultLimits())
}

// Canonical returns the normalized canonical spelling of the exact value.
// Values with adjusted decimal exponents from -6 through 20 use plain decimal
// notation. Other values use lowercase scientific notation with one digit
// before the decimal point and no exponent plus sign.
func (n Number) Canonical() (string, error) {
	return canonicalNumberString(string(n))
}

func canonicalNumberString(lexeme string) (string, error) {
	parts, err := decimalPartsFor(lexeme)
	if err != nil {
		return "", err
	}
	if parts.digits == "0" {
		return "0", nil
	}

	adjusted := new(big.Int).SetInt64(int64(len(parts.digits) - 1))
	adjusted.Sub(adjusted, parts.scale)
	minPlain := big.NewInt(-6)
	maxPlain := big.NewInt(20)
	if adjusted.Cmp(minPlain) >= 0 && adjusted.Cmp(maxPlain) <= 0 {
		// In the plain range the number of zeroes is bounded by the range
		// itself plus the input coefficient length, so converting scale to an
		// int cannot overflow or allocate from an attacker-controlled exponent.
		scale := parts.scale.Int64()
		result := renderPlainDecimal(parts.digits, scale)
		if parts.negative {
			return "-" + result, nil
		}
		return result, nil
	}

	result := parts.digits[:1]
	if len(parts.digits) > 1 {
		result += "." + parts.digits[1:]
	}
	result += "e" + adjusted.String()
	if parts.negative {
		result = "-" + result
	}
	return result, nil
}

func renderPlainDecimal(digits string, scale int64) string {
	point := int64(len(digits)) - scale
	switch {
	case point <= 0:
		return "0." + strings.Repeat("0", int(-point)) + digits
	case point >= int64(len(digits)):
		return digits + strings.Repeat("0", int(point-int64(len(digits))))
	default:
		return digits[:point] + "." + digits[point:]
	}
}

// Int64 parses an integer number without a floating-point intermediary.
func (n Number) Int64() (int64, error) {
	parts, err := decimalPartsFor(string(n))
	if err != nil || parts.digits == "0" {
		if err != nil {
			return 0, strconv.ErrRange
		}
		return 0, nil
	}
	if parts.scale.Sign() > 0 {
		return 0, strconv.ErrRange
	}
	digits, ok := integerDigits(parts)
	if !ok {
		return 0, strconv.ErrRange
	}
	if parts.negative {
		digits = "-" + digits
	}
	value, ok := new(big.Int).SetString(digits, 10)
	if !ok || !value.IsInt64() {
		return 0, strconv.ErrRange
	}
	return value.Int64(), nil
}

// Uint64 parses a non-negative integer without a floating-point intermediary.
func (n Number) Uint64() (uint64, error) {
	parts, err := decimalPartsFor(string(n))
	if err != nil || parts.negative {
		return 0, strconv.ErrRange
	}
	if parts.digits == "0" {
		return 0, nil
	}
	if parts.scale.Sign() > 0 {
		return 0, strconv.ErrRange
	}
	digits, ok := integerDigits(parts)
	if !ok {
		return 0, strconv.ErrRange
	}
	value, ok := new(big.Int).SetString(digits, 10)
	if !ok || !value.IsUint64() {
		return 0, strconv.ErrRange
	}
	return value.Uint64(), nil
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

func integerDigits(parts decimalParts) (string, bool) {
	if parts.scale.Sign() > 0 {
		return "", false
	}
	if !parts.scale.IsInt64() {
		return "", false
	}
	zeroes := parts.scale.Int64()
	if zeroes < 0 {
		zeroes = -zeroes
	}
	if zeroes > int64(^uint(0)>>1)-int64(len(parts.digits)) {
		return "", false
	}
	return parts.digits + strings.Repeat("0", int(zeroes)), true
}

func (p decimalParts) rational(limits Limits) (*big.Rat, error) {
	if p.digits == "0" {
		return new(big.Rat), nil
	}
	if len(p.digits) > limits.MaxNumberDigits || !p.scale.IsInt64() {
		return nil, strconv.ErrRange
	}
	scale := p.scale.Int64()
	if scale > limits.MaxNumberExponent || scale < -limits.MaxNumberExponent {
		return nil, strconv.ErrRange
	}
	numerator, ok := new(big.Int).SetString(p.digits, 10)
	if !ok {
		return nil, strconv.ErrSyntax
	}
	if p.negative {
		numerator.Neg(numerator)
	}
	if scale >= 0 {
		denominator := new(big.Int).Exp(big.NewInt(10), big.NewInt(scale), nil)
		return new(big.Rat).SetFrac(numerator, denominator), nil
	}
	numerator.Mul(numerator, new(big.Int).Exp(big.NewInt(10), big.NewInt(-scale), nil))
	return new(big.Rat).SetInt(numerator), nil
}

func decimalPartsFor(s string) (decimalParts, error) {
	if !validNumberLexeme(s) {
		return decimalParts{}, strconv.ErrSyntax
	}
	negative := strings.HasPrefix(s, "-")
	if negative {
		s = s[1:]
	}

	exponent := new(big.Int)
	if i := strings.IndexAny(s, "eE"); i >= 0 {
		exponentText := strings.ReplaceAll(s[i+1:], "_", "")
		if _, ok := exponent.SetString(exponentText, 10); !ok {
			return decimalParts{}, strconv.ErrSyntax
		}
		s = s[:i]
	}
	fracDigits := 0
	if i := strings.IndexByte(s, '.'); i >= 0 {
		fracDigits = len(strings.ReplaceAll(s[i+1:], "_", ""))
		s = s[:i] + s[i+1:]
	}
	digits := strings.ReplaceAll(s, "_", "")
	digits = strings.TrimLeft(digits, "0")
	if digits == "" {
		return decimalParts{digits: "0", scale: new(big.Int)}, nil
	}
	trailing := len(digits) - len(strings.TrimRight(digits, "0"))
	if trailing != 0 {
		digits = strings.TrimRight(digits, "0")
	}
	scale := new(big.Int).SetInt64(int64(fracDigits - trailing))
	scale.Sub(scale, exponent)
	return decimalParts{negative: negative, digits: digits, scale: scale}, nil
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
