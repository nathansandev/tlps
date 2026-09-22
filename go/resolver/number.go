package resolver

import (
	"math"
	"math/big"
	"strconv"
	"strings"
)

// numberLexeme preserves exact source spelling while providing the arithmetic
// needed by semantic range checks. It is intentionally not the root Number
// type, which keeps this stage independently usable.
type numberLexeme string

type decimalParts struct {
	negative bool
	digits   string
	scale    *big.Int
}

func (n numberLexeme) equal(other numberLexeme) bool {
	a, ea := decimalPartsFor(string(n))
	b, eb := decimalPartsFor(string(other))
	if ea != nil || eb != nil {
		return false
	}
	if a.digits == "0" || b.digits == "0" {
		return a.digits == "0" && b.digits == "0"
	}
	return a.negative == b.negative && a.digits == b.digits && a.scale.Cmp(b.scale) == 0
}

func (n numberLexeme) rational(l Limits) (*big.Rat, error) {
	l = normalizeLimits(l)
	if err := numberLimitError(string(n), l); err != nil {
		return nil, err
	}
	p, err := decimalPartsFor(string(n))
	if err != nil {
		return nil, err
	}
	if p.digits == "0" {
		return new(big.Rat), nil
	}
	if len(p.digits) > l.MaxNumberDigits || !p.scale.IsInt64() {
		return nil, strconv.ErrRange
	}
	scale := p.scale.Int64()
	maxExponent := big.NewInt(l.MaxNumberExponent)
	minExponent := new(big.Int).Neg(maxExponent)
	if big.NewInt(scale).Cmp(maxExponent) > 0 || big.NewInt(scale).Cmp(minExponent) < 0 {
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
		return new(big.Rat).SetFrac(numerator, new(big.Int).Exp(big.NewInt(10), big.NewInt(scale), nil)), nil
	}
	numerator.Mul(numerator, new(big.Int).Exp(big.NewInt(10), big.NewInt(-scale), nil))
	return new(big.Rat).SetInt(numerator), nil
}

func (n numberLexeme) float32() (float32, error) {
	if !validNumberLexeme(string(n)) {
		return 0, strconv.ErrSyntax
	}
	v, err := strconv.ParseFloat(strings.ReplaceAll(string(n), "_", ""), 32)
	return float32(v), err
}

func (n numberLexeme) float64() (float64, error) {
	if !validNumberLexeme(string(n)) {
		return 0, strconv.ErrSyntax
	}
	return strconv.ParseFloat(strings.ReplaceAll(string(n), "_", ""), 64)
}

func validateNumber(n string, typ TypeKind, limits Limits) error {
	limits = normalizeLimits(limits)
	if !validNumberLexeme(n) {
		return strconv.ErrSyntax
	}
	if err := numberLimitError(n, limits); err != nil {
		return err
	}
	lexeme := numberLexeme(n)
	switch typ {
	case TypeNumber:
		_, err := lexeme.rational(limits)
		return err
	case TypeInt8, TypeInt16, TypeInt32, TypeInt64,
		TypeUint8, TypeUint16, TypeUint32, TypeUint64:
		value, err := lexeme.rational(limits)
		if err != nil || !value.IsInt() {
			return strconv.ErrRange
		}
		bits := map[TypeKind]int{
			TypeInt8: 8, TypeInt16: 16, TypeInt32: 32, TypeInt64: 64,
			TypeUint8: 8, TypeUint16: 16, TypeUint32: 32, TypeUint64: 64,
		}[typ]
		if strings.HasPrefix(string(typ), "uint") {
			max := new(big.Int).Sub(new(big.Int).Lsh(big.NewInt(1), uint(bits)), big.NewInt(1))
			if value.Sign() < 0 || value.Num().Cmp(max) > 0 {
				return strconv.ErrRange
			}
			return nil
		}
		min := new(big.Int).Neg(new(big.Int).Lsh(big.NewInt(1), uint(bits-1)))
		max := new(big.Int).Sub(new(big.Int).Lsh(big.NewInt(1), uint(bits-1)), big.NewInt(1))
		if value.Num().Cmp(min) < 0 || value.Num().Cmp(max) > 0 {
			return strconv.ErrRange
		}
	case TypeFloat32:
		v, err := lexeme.float32()
		if err != nil || math.IsInf(float64(v), 0) || math.IsNaN(float64(v)) {
			return strconv.ErrRange
		}
	case TypeFloat64:
		v, err := lexeme.float64()
		if err != nil || math.IsInf(v, 0) || math.IsNaN(v) {
			return strconv.ErrRange
		}
	}
	return nil
}

func numberLimitError(s string, limits Limits) error {
	if numberDigitCount(s) > limits.MaxNumberDigits || !exponentMagnitudeWithin(s, limits.MaxNumberExponent) {
		return strconv.ErrRange
	}
	return nil
}

func numberDigitCount(s string) int {
	count := 0
	for i := 0; i < len(s); i++ {
		if s[i] >= '0' && s[i] <= '9' {
			count++
		}
	}
	return count
}

func exponentMagnitudeWithin(s string, max int64) bool {
	index := strings.IndexAny(s, "eE")
	if index < 0 {
		return true
	}
	exponent := s[index+1:]
	if len(exponent) > 0 && (exponent[0] == '+' || exponent[0] == '-') {
		exponent = exponent[1:]
	}
	first := -1
	digits := 0
	for i := 0; i < len(exponent); i++ {
		if exponent[i] == '_' {
			continue
		}
		if first < 0 && exponent[i] != '0' {
			first = i
		}
		if first >= 0 {
			digits++
		}
	}
	if first < 0 {
		return true
	}
	maxText := strconv.FormatInt(max, 10)
	if digits != len(maxText) {
		return digits < len(maxText)
	}
	position := 0
	for i := first; i < len(exponent); i++ {
		if exponent[i] == '_' {
			continue
		}
		if exponent[i] != maxText[position] {
			return exponent[i] < maxText[position]
		}
		position++
	}
	return true
}

func validNumberLexeme(s string) bool {
	if s == "" {
		return false
	}
	i := 0
	if s[0] == '-' {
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
		if _, ok := exponent.SetString(strings.ReplaceAll(s[i+1:], "_", ""), 10); !ok {
			return decimalParts{}, strconv.ErrSyntax
		}
		s = s[:i]
	}
	fracDigits := 0
	if i := strings.IndexByte(s, '.'); i >= 0 {
		fracDigits = len(strings.ReplaceAll(s[i+1:], "_", ""))
		s = s[:i] + s[i+1:]
	}
	digits := strings.TrimLeft(strings.ReplaceAll(s, "_", ""), "0")
	if digits == "" {
		return decimalParts{digits: "0", scale: new(big.Int)}, nil
	}
	trailing := len(digits) - len(strings.TrimRight(digits, "0"))
	digits = strings.TrimRight(digits, "0")
	scale := new(big.Int).SetInt64(int64(fracDigits - trailing))
	scale.Sub(scale, exponent)
	return decimalParts{negative: negative, digits: digits, scale: scale}, nil
}

func decimalPartsForWithLimits(s string, limits Limits) (decimalParts, error) {
	if !validNumberLexeme(s) {
		return decimalParts{}, strconv.ErrSyntax
	}
	limits = normalizeLimits(limits)
	if err := numberLimitError(s, limits); err != nil {
		return decimalParts{}, err
	}
	return decimalPartsFor(s)
}
