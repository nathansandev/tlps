package tlps

import (
	"errors"
	"reflect"
	"testing"
)

func TestDocumentNamedDecodeDoesNotChangeRoot(t *testing.T) {
	doc, err := Parse([]byte(`
		const first = { value: 1 };
		const second = { value: 2 };
		default first;
	`))
	if err != nil {
		t.Fatal(err)
	}
	type value struct {
		Value int `tlps:"value"`
	}
	var selected value
	if err := doc.DecodeNamed("second", &selected); err != nil {
		t.Fatal(err)
	}
	if selected.Value != 2 {
		t.Fatalf("selected value = %d, want 2", selected.Value)
	}
	var root map[string]any
	if err := doc.Decode(&root); err != nil {
		t.Fatal(err)
	}
	if len(root) != 2 || !doc.Has("first") || !doc.Has("second") {
		t.Fatalf("root = %#v, want both named values", root)
	}
}

func TestDocumentReferencesDecodeNamedValue(t *testing.T) {
	doc, err := Parse([]byte(`const base = { value: 7 }; const copy = base;`))
	if err != nil {
		t.Fatal(err)
	}
	var value map[string]any
	if err := doc.DecodeNamed("copy", &value); err != nil {
		t.Fatal(err)
	}
	if value["value"] != Number("7") {
		t.Fatalf("copy = %#v", value)
	}
	if _, err := Parse([]byte(`const copy = base; const base = 7;`)); err == nil {
		t.Fatal("forward reference should fail")
	}
}

func TestDocumentRejectsDuplicateKeysAndInvalidDefault(t *testing.T) {
	if _, err := Parse([]byte(`const value = { key: 1, key: 2 };`)); !errors.Is(err, ErrDuplicateKey) {
		t.Fatalf("duplicate key error = %v", err)
	}
	if _, err := Parse([]byte(`const value = 1; default value; const other = 2;`)); err == nil {
		t.Fatal("declaration after default should fail")
	}
	if _, err := Parse([]byte(`const value = 1; default missing;`)); err == nil {
		t.Fatal("default target must exist")
	}
}

func TestDocumentLimitsAndBuilder(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxArrayEntries = 1
	if _, err := ParseWithLimits([]byte(`const values = [1, 2];`), limits); err == nil {
		t.Fatal("array limit should fail")
	}
	b := NewBuilder()
	if err := b.Const("alpha", map[string]any{"value": 3}); err != nil {
		t.Fatal(err)
	}
	if err := b.Const("beta", "ok"); err != nil {
		t.Fatal(err)
	}
	if err := b.Default("alpha"); err != nil {
		t.Fatal(err)
	}
	doc, err := b.Build()
	if err != nil {
		t.Fatal(err)
	}
	data, err := doc.Marshal()
	if err != nil {
		t.Fatal(err)
	}
	if _, err := Parse(data); err != nil {
		t.Fatalf("marshaled document is not parseable: %v", err)
	}
	if err := b.Default("beta"); err == nil {
		t.Fatal("repeated default declarations should fail")
	}
	if err := NewBuilder().Const("bad name", 1); err == nil {
		t.Fatal("invalid builder names should fail")
	}
}

func TestDocumentRootAndDefault(t *testing.T) {
	input := []byte(`
		const defaults = { host: "0.0.0.0", port: 80 };
		const production = { host: "example.com", port: 443 };
		default production;
	`)
	doc, err := Parse(input)
	if err != nil {
		t.Fatalf("Parse failed: %v", err)
	}
	if got := doc.Names(); len(got) != 2 || got[0] != "defaults" || got[1] != "production" {
		t.Fatalf("Names = %#v, want source order", got)
	}
	if name, ok := doc.DefaultName(); !ok || name != "production" {
		t.Fatalf("DefaultName = %q, %v", name, ok)
	}

	var cfg struct {
		Host string  `tlps:"host"`
		Port float64 `tlps:"port"`
	}
	if err := doc.DecodeDefault(&cfg); err != nil {
		t.Fatalf("DecodeDefault failed: %v", err)
	}
	if cfg.Host != "example.com" {
		t.Errorf("Host = %q, want %q", cfg.Host, "example.com")
	}
	if cfg.Port != 443 {
		t.Errorf("Port = %f, want %f", cfg.Port, 443.0)
	}

	var root map[string]any
	if err := doc.Decode(&root); err != nil {
		t.Fatalf("Decode root failed: %v", err)
	}
	if !doc.Has("defaults") || !doc.Has("production") || root["defaults"] == nil {
		t.Fatalf("root lost a top-level value: %#v", root)
	}
}

func TestStructDefaultsAreDeepCopied(t *testing.T) {
	t.Run("slice defaults are independent across instantiations", func(t *testing.T) {
		input := `
			struct Bag { items = [1, 2, 3] }
			const a = Bag{}
			const b = Bag{}
		`
		var result map[string]any
		assertUnmarshalOK(t, input, &result)
		a, _ := result["a"].(map[string]any)
		b, _ := result["b"].(map[string]any)
		if a == nil || b == nil {
			t.Fatalf("expected a and b in result, got %v", result)
		}
		aItems, _ := a["items"].([]any)
		bItems, _ := b["items"].([]any)
		if len(aItems) == 0 || len(bItems) == 0 {
			t.Fatalf("expected non-empty items in a and b")
		}
		aItems[0] = 999
		if bItems[0] == 999 {
			t.Errorf("slice defaults are shared: mutating a's items affected b's")
		}
	})

	t.Run("map defaults are independent across instantiations", func(t *testing.T) {
		input := `
			struct Box { meta = { v: 1 } }
			const a = Box{}
			const b = Box{}
		`
		var result map[string]any
		assertUnmarshalOK(t, input, &result)
		a, _ := result["a"].(map[string]any)
		b, _ := result["b"].(map[string]any)
		if a == nil || b == nil {
			t.Fatalf("expected a and b in result, got %v", result)
		}
		aMeta, _ := a["meta"].(map[string]any)
		bMeta, _ := b["meta"].(map[string]any)
		if aMeta == nil || bMeta == nil {
			t.Fatalf("expected meta in a and b")
		}
		aMeta["v"] = 999
		if bMeta["v"] == 999 {
			t.Errorf("map defaults are shared: mutating a's meta affected b's")
		}
	})
}

func TestReferencesShareParseTreeAndCloneAtExposure(t *testing.T) {
	doc, err := Parse([]byte(`const base = { value: 1 }; const first = base; const second = base;`))
	if err != nil {
		t.Fatal(err)
	}
	if doc.values["base"] != doc.values["first"] || doc.values["base"] != doc.values["second"] {
		t.Fatal("references should share the immutable parse tree")
	}

	var root map[string]any
	if err := doc.Decode(&root); err != nil {
		t.Fatal(err)
	}
	root["first"].(map[string]any)["value"] = Number("99")
	if got := root["second"].(map[string]any)["value"]; got != Number("1") {
		t.Fatalf("exposed reference values share mutable storage: got %v", got)
	}
}

func TestDeterministicObjectTraversalAndStructOverrideOrder(t *testing.T) {
	input := `const config = { first: "bad", second: 2, third: true };`
	doc, err := Parse([]byte(input))
	if err != nil {
		t.Fatal(err)
	}
	if got, want := doc.values["config"].objectKeys, []string{"first", "second", "third"}; !reflect.DeepEqual(got, want) {
		t.Fatalf("object keys = %#v, want %#v", got, want)
	}
	type config struct {
		First  float64 `tlps:"first"`
		Second string  `tlps:"second"`
		Third  bool    `tlps:"third"`
	}
	var firstErr string
	for i := 0; i < 20; i++ {
		var got config
		err := doc.DecodeNamed("config", &got)
		if err == nil {
			t.Fatal("invalid object decoded successfully")
		}
		if i == 0 {
			firstErr = err.Error()
		} else if err.Error() != firstErr {
			t.Fatalf("diagnostic changed on iteration %d:\nfirst: %s\nnow: %s", i, firstErr, err)
		}
	}

	input = `struct Settings { first = 1; second = 2; third = 3 } const value = Settings{third = 30, first = 10}`
	doc, err = Parse([]byte(input))
	if err != nil {
		t.Fatal(err)
	}
	inst := doc.values["value"]
	if got, want := inst.objectKeys, []string{"first", "second", "third"}; !reflect.DeepEqual(got, want) {
		t.Fatalf("instantiation keys = %#v, want %#v", got, want)
	}
	if got := inst.object["first"].numberVal; got != Number("10") {
		t.Fatalf("first override = %q, want 10", got)
	}
	if got := inst.object["third"].numberVal; got != Number("30") {
		t.Fatalf("third override = %q, want 30", got)
	}
}

func TestSchemaOnlyAndTypedEquality(t *testing.T) {
	a, err := Parse([]byte(`type Name = string; struct Empty {}`))
	if err != nil {
		t.Fatal(err)
	}
	if len(a.Names()) != 0 || len(a.Schema().Declarations()) != 2 || a.Root().Category() != CategoryObject {
		t.Fatalf("schema-only document was not retained")
	}
	b, err := Parse([]byte(`type Name = string; const x: Name = "ok";`))
	if err != nil {
		t.Fatal(err)
	}
	c, err := Parse([]byte(`const x = "ok";`))
	if err != nil {
		t.Fatal(err)
	}
	if b.Equal(c) {
		t.Fatal("typed equality erased alias identity")
	}
	refDoc, err := Parse([]byte(`const a = 1; const b = a;`))
	if err != nil {
		t.Fatal(err)
	}
	canonical, err := refDoc.marshalDocument()
	if err != nil {
		t.Fatal(err)
	}
	reparsed, err := Parse(canonical)
	if err != nil || !refDoc.Equal(reparsed) {
		t.Fatalf("reference canonical roundtrip: %q, %v", canonical, err)
	}
	if !docValueEqual(t, `const x = 1;`, `const x = 1.0;`) {
		t.Fatal("number semantic equality failed")
	}
	mixed, err := Parse([]byte(`type Port = uint16; struct Server { port: Port = 80 } const value = Server!{extra = true};`))
	if err != nil {
		t.Fatal(err)
	}
	encoded, err := mixed.Marshal()
	if err != nil {
		t.Fatal(err)
	}
	reparsed2, err := Parse(encoded)
	if err != nil {
		t.Fatalf("canonical schema output = %s: %v", encoded, err)
	}
	if len(reparsed2.Schema().Declarations()) != len(mixed.Schema().Declarations()) || !reparsed2.Equal(mixed) {
		t.Fatalf("canonical roundtrip lost typed declarations: %s", encoded)
	}
}

func TestBuilderRejectsBuiltinNames(t *testing.T) {
	for _, name := range []string{"string", "number", "array", "map", "tuple", "optional", "null"} {
		if err := NewBuilder().Const(name, 1); err == nil {
			t.Errorf("builder accepted reserved name %q", name)
		}
		if _, err := Parse([]byte("const " + name + " = 1;")); err == nil {
			t.Errorf("parse accepted reserved name %q", name)
		}
	}
}

func docValueEqual(t *testing.T, left, right string) bool {
	t.Helper()
	a, err := Parse([]byte(left))
	if err != nil {
		t.Fatal(err)
	}
	b, err := Parse([]byte(right))
	if err != nil {
		t.Fatal(err)
	}
	return a.Value("x").Equal(b.Value("x"))
}
