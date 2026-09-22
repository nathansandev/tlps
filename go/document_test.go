package tlps

import (
	"bytes"
	"errors"
	"reflect"
	"sync"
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

func TestFailedParsingAndValidationDoNotPublishDocuments(t *testing.T) {
	for _, test := range []struct {
		name   string
		source string
	}{
		{name: "syntax", source: `const value = ;`},
		{name: "validation", source: `const first = 1; const second = missing;`},
		{name: "limit", source: `const value = 1;`},
	} {
		t.Run(test.name, func(t *testing.T) {
			limits := DefaultLimits()
			if test.name == "limit" {
				limits.MaxTokens = 1
			}
			document, err := ParseWithLimits([]byte(test.source), limits)
			if err == nil {
				t.Fatal("failed input was accepted")
			}
			if document != nil {
				t.Fatal("failed input published a partial document")
			}
			if test.name != "limit" {
				destination := map[string]any{"sentinel": Number("7")}
				if err := Unmarshal([]byte(test.source), &destination); err == nil {
					t.Fatal("failed input decoded successfully")
				}
				if len(destination) != 1 || destination["sentinel"] != Number("7") {
					t.Fatalf("destination changed after parse failure: %#v", destination)
				}
			}
		})
	}
}

func TestConversionFailureUsesAcceptedDestinationMutationPolicy(t *testing.T) {
	document, err := Parse([]byte(`const first = 1; const second = "not an integer";`))
	if err != nil {
		t.Fatal(err)
	}
	type destination struct {
		First  int `tlps:"first"`
		Second int `tlps:"second"`
	}
	value := destination{First: 7, Second: 9}
	if err := document.Decode(&value); err == nil {
		t.Fatal("conversion failure was not reported")
	}
	if value.First != 1 || value.Second != 9 {
		t.Fatalf("struct destination after conversion failure = %#v, want accepted prefix mutation", value)
	}

	mapValue := map[string]int{"preserved": 7}
	if err := document.Decode(&mapValue); err == nil {
		t.Fatal("map conversion failure was not reported")
	}
	if mapValue["first"] != 1 || mapValue["preserved"] != 7 {
		t.Fatalf("map destination after conversion failure = %#v, want accepted prefix mutation", mapValue)
	}
}

func TestPublishedViewsDefensivelyExposeSlicesTypesMapsAndOrigins(t *testing.T) {
	document, err := Parse([]byte(`type Choice = string | number; struct Item { name: string = "default"; choice: Choice } const first = Item{name = "one", choice = "text"}; const second = first;`))
	if err != nil {
		t.Fatal(err)
	}

	names := document.Names()
	names[0] = "changed"
	if document.Names()[0] != "first" {
		t.Fatal("Document.Names exposed mutable storage")
	}
	declarations := document.Declarations()
	declarations[0] = nil
	if document.Declarations()[0] == nil {
		t.Fatal("Document.Declarations exposed mutable storage")
	}
	rootKeys := document.Root().Keys()
	rootKeys[0] = "changed"
	if document.Root().Keys()[0] != "first" {
		t.Fatal("Document.Root exposed mutable key storage")
	}

	schema := document.Schema()
	schemaDeclarations := schema.Declarations()
	schemaDeclarations[0] = nil
	if schema.Declarations()[0] == nil {
		t.Fatal("Schema.Declarations exposed mutable storage")
	}
	types := schema.Types()
	types[0] = nil
	if schema.Types()[0] == nil {
		t.Fatal("Schema.Types exposed mutable storage")
	}
	choice := schema.Lookup("Choice")
	branches := choice.Branches()
	branches[0] = nil
	if choice.Branches()[0] == nil {
		t.Fatal("Type.Branches exposed mutable storage")
	}
	categories := choice.Categories()
	categories[0] = "changed"
	if choice.Categories()[0] == "changed" {
		t.Fatal("Type.Categories exposed mutable storage")
	}
	identityChain := choice.IdentityChain()
	identityChain[0] = nil
	if choice.IdentityChain()[0] == nil {
		t.Fatal("Type.IdentityChain exposed mutable storage")
	}

	item := schema.Declaration("Item")
	dependencies := schema.Declaration("second").Dependencies()
	if len(dependencies) != 1 || dependencies[0] != "first" {
		t.Fatalf("reference dependencies = %#v", dependencies)
	}
	dependencies[0] = "changed"
	if schema.Declaration("second").Dependencies()[0] != "first" {
		t.Fatal("Declaration.Dependencies exposed mutable storage")
	}
	fields := item.Struct().Fields()
	fields[0] = nil
	if item.Struct().Fields()[0] == nil {
		t.Fatal("StructSchema.Fields exposed mutable storage")
	}
	fieldType := item.Struct().Fields()[0].Type()
	if fieldType == nil || fieldType.String() != "string" {
		t.Fatalf("field type = %v", fieldType)
	}

	first := document.Value("first")
	keys := first.Keys()
	keys[0] = "changed"
	if first.Keys()[0] != "name" {
		t.Fatal("Value.Keys exposed mutable storage")
	}
	children := first.Children()
	children[0] = nil
	if first.Children()[0] == nil {
		t.Fatal("Value.Children exposed mutable storage")
	}
	origin := schema.Declaration("second").Value().Origin()
	if origin != "const reference" || schema.Declaration("second").Value().Origin() != origin {
		t.Fatalf("reference origin = %q", origin)
	}

	var firstRoot map[string]any
	if err := document.Decode(&firstRoot); err != nil {
		t.Fatal(err)
	}
	firstRoot["first"].(map[string]any)["name"] = "changed"
	var secondRoot map[string]any
	if err := document.Decode(&secondRoot); err != nil {
		t.Fatal(err)
	}
	if secondRoot["first"].(map[string]any)["name"] != "one" {
		t.Fatal("decoded maps exposed shared mutable document storage")
	}
}

func TestConcurrentDocumentReadsEncodesAndConversionsAreStable(t *testing.T) {
	document, err := Parse([]byte(`type Choice = string | number; struct Item { name: string = "default"; choice: Choice } const first = Item{name = "one", choice = "text"}; const second = first;`))
	if err != nil {
		t.Fatal(err)
	}
	want, err := document.Marshal()
	if err != nil {
		t.Fatal(err)
	}
	type item struct {
		Name   string `tlps:"name"`
		Choice string `tlps:"choice"`
	}
	const workers = 8
	const iterations = 20
	errorsCh := make(chan error, workers)
	var group sync.WaitGroup
	group.Add(workers)
	for worker := 0; worker < workers; worker++ {
		go func() {
			defer group.Done()
			for iteration := 0; iteration < iterations; iteration++ {
				data, err := document.Marshal()
				if err != nil {
					errorsCh <- err
					return
				}
				if !bytes.Equal(data, want) {
					errorsCh <- errors.New("concurrent document encoding changed bytes")
					return
				}
				if document.Schema().Lookup("Choice").String() != "Choice" || document.Value("first").Keys()[0] != "name" {
					errorsCh <- errors.New("concurrent introspection changed published metadata")
					return
				}
				var decoded item
				if err := document.DecodeNamed("first", &decoded); err != nil {
					errorsCh <- err
					return
				}
				if decoded.Name != "one" || decoded.Choice != "text" {
					errorsCh <- errors.New("concurrent conversion changed decoded values")
					return
				}
			}
		}()
	}
	group.Wait()
	close(errorsCh)
	for err := range errorsCh {
		t.Fatal(err)
	}
}
