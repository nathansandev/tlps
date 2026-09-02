package tlps

import "testing"

func TestNumberOperations(t *testing.T) {
	value := Number("1_000.50e-1")
	if value.String() != "1_000.50e-1" {
		t.Fatalf("String() = %q, want original lexeme", value.String())
	}
	if value.Equal(Number("100.05")) == false {
		t.Fatal("Equal did not compare mathematical values")
	}
	if !Number("-0").Equal(Number("0.0")) {
		t.Fatal("equivalent zero spellings are not equal")
	}
	if value.IsIntegral() {
		t.Fatal("fractional number reported as integral")
	}
	if got, err := Number("1_000e-2").Canonical(); err != nil || got != "10" {
		t.Fatal("canonical result was not normalized")
	}
	rat, err := value.Rational()
	if err != nil {
		t.Fatal(err)
	}
	if got := rat.RatString(); got != "2001/20" {
		t.Fatalf("Rational() = %s, want 2001/20", got)
	}
	if got, err := Number("42").Int64(); err != nil || got != 42 {
		t.Fatalf("Int64() = %d, %v", got, err)
	}
	if got, err := Number("42").Uint64(); err != nil || got != 42 {
		t.Fatalf("Uint64() = %d, %v", got, err)
	}
	if got, err := Number("3.5").Float64(); err != nil || got != 3.5 {
		t.Fatalf("Float64() = %v, %v", got, err)
	}
	if got, err := Number("3.5").Float32(); err != nil || got != float32(3.5) {
		t.Fatalf("Float32() = %v, %v", got, err)
	}
}

func TestNumberOperationsRejectInvalidOrInexactConversions(t *testing.T) {
	if _, err := Number("1.5").Int64(); err == nil {
		t.Fatal("fractional Int64 conversion should fail")
	}
	if _, err := Number("-1").Uint64(); err == nil {
		t.Fatal("negative Uint64 conversion should fail")
	}
	if _, err := Number("1e+").Float64(); err == nil {
		t.Fatal("invalid Float64 conversion should fail")
	}
	if _, err := Number("1/2").Rational(); err == nil {
		t.Fatal("invalid Rational conversion should fail")
	}
	if _, err := Number("1/2").Canonical(); err == nil {
		t.Fatal("invalid Canonical conversion should fail")
	}
}

func TestNumberConversionAcceptsValidSeparators(t *testing.T) {
	value, err := Number("1_0e1").Int64()
	if err != nil || value != 100 {
		t.Fatalf("Number.Int64() = %d, %v, want 100", value, err)
	}
}
