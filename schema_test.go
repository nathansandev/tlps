package tlps

import (
	"errors"
	"testing"
)

func TestTypedStructFieldsAndRecursiveDescriptorHook(t *testing.T) {
	doc, err := Parse([]byte(`struct Node { value: int64 next: optional<Node> } const root = Node{value = 1};`))
	if err != nil {
		t.Fatal(err)
	}
	fields := doc.Schema().Declaration("Node").Struct().Fields()
	if len(fields) != 2 || !fields[0].Required() || fields[1].Required() || fields[1].Type().String() != "optional<Node>" {
		t.Fatalf("fields = %#v", fields)
	}
	if got := doc.Value("root").Type().String(); got != "Node" {
		t.Fatalf("root type = %q", got)
	}
	if _, err := Parse([]byte(`struct Node { next: Node }`)); err == nil || !errors.Is(err, ErrUnguardedRecursion) {
		t.Fatalf("unguarded recursion error = %v", err)
	}
}

func TestUnmarshalStructDefinition(t *testing.T) {
	okCases := []struct {
		name  string
		input string
	}{
		{"empty struct", `struct Empty {}`},
		{"single field with default", `struct Point { x = 0 }`},
		{"multiple fields with semicolons", `struct Weapon { name = ""; damage = 0; rarity = "common" }`},
		{"multiple fields without trailing semicolon", `struct Point { x = 0; y = 0 }`},
		{"field with string default", `struct W { name = "sword" }`},
		{"field with number default", `struct W { damage = 99.5 }`},
		{"field with bool default", `struct W { enabled = false }`},
		{"field with null default", `struct W { value = null }`},
		{"field with array default", `struct W { items = [1, 2, 3] }`},
		{"field with map default", `struct W { meta = { version: "1.0" } }`},
		{"nested struct default", `
			struct Stats { health = 100; mana = 50 }
			struct Player { name = "Hero"; stats = Stats{} }
		`},
	}
	for _, tc := range okCases {
		t.Run(tc.name, func(t *testing.T) {
			var cfg struct{}
			assertUnmarshalOK(t, tc.input, &cfg)
		})
	}

	errCases := []struct {
		name     string
		input    string
		sentinel error
	}{
		{"duplicate field", `struct Bad { x = 1; x = 2 }`, ErrDuplicateField},
		{"duplicate struct definition", `
			struct Weapon { name = "" }
			struct Weapon { damage = 0 }
		`, ErrDuplicateStructDefinition},
		{"missing struct name", `struct { x = 0 }`, nil},
		{"missing opening brace", `struct Weapon x = 0 }`, nil},
		{"missing field name", `struct W { = 0 }`, nil},
	}
	for _, tc := range errCases {
		t.Run("error/"+tc.name, func(t *testing.T) {
			var cfg struct{}
			_ = assertUnmarshalError(t, tc.input, &cfg, tc.sentinel)
		})
	}
}
