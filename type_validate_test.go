package tlps

import (
	"errors"
	"testing"
)

func TestEnumAliasAndUnionValidation(t *testing.T) {
	doc, err := Parse([]byte(`type Text = string; enum Mode: string { dev = "dev"; prod = "prod" } const mode: Mode = "dev"; const choice: int8 | string = "ok";`))
	if err != nil {
		t.Fatal(err)
	}
	mode := doc.Value("mode")
	if mode.EnumName() != "Mode" || mode.EnumMember() != "dev" || mode.Type().String() != "Mode" {
		t.Fatalf("enum metadata missing: type=%v enum=%s/%s", mode.Type(), mode.EnumName(), mode.EnumMember())
	}
	if _, err := Parse([]byte(`type Choice = string | string;`)); err == nil || !errors.Is(err, ErrDuplicateBranch) {
		t.Fatalf("duplicate union branch error = %v", err)
	}
	if _, err := Parse([]byte(`type X = optional<optional<string>>;`)); err == nil || !errors.Is(err, ErrInvalidOptional) {
		t.Fatalf("nested optional error = %v", err)
	}
	if _, err := Parse([]byte(`const x: array<optional<string>> = [];`)); err == nil || !errors.Is(err, ErrInvalidOptional) {
		t.Fatalf("optional nested in composite error = %v", err)
	}
}
