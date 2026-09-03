package tlps

import (
	"testing"
)

func TestStandaloneTypeParser(t *testing.T) {
	typ, err := ParseType(`array<tuple<string, number> | map<bool>>`)
	if err != nil {
		t.Fatal(err)
	}
	if got := typ.String(); got != `array<tuple<string, number> | map<bool>>` {
		t.Fatalf("type = %q", got)
	}
	for _, expression := range []string{`array<>`, `map<string, bool>`, `tuple<>`, `optional<string, number>`, `string?`, `Array<string>`, `optional<optional<string>>`, `Foo<string>`} {
		if _, err := ParseType(expression); err == nil {
			t.Errorf("%q unexpectedly parsed", expression)
		}
	}
}
