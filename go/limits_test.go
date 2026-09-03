package tlps

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestDecoderEnforcesInputLimitWhileReading(t *testing.T) {
	decoder := NewDecoder(strings.NewReader(`const value = "too large";`))
	limits := DefaultLimits()
	limits.MaxInputBytes = 8
	decoder.SetLimits(limits)
	if _, err := decoder.Parse(); err == nil {
		t.Fatal("stream decoder should reject input over the configured byte limit")
	}
}

func TestReferenceMaterializationHonorsNodeLimit(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxValueNodes = 3
	doc, err := ParseWithLimits([]byte(`const base = { value: 1 }; const copy = base;`), limits)
	if err != nil {
		t.Fatal(err)
	}
	var root map[string]any
	if err := doc.Decode(&root); err == nil || !strings.Contains(err.Error(), "materialization") {
		t.Fatalf("Decode error = %v, want bounded materialization error", err)
	}
}

func TestTypedReferenceExpansionHonorsNodeLimit(t *testing.T) {
	input := `
		const leaf = { value: 1 };
		const levelOne = [leaf, leaf];
		const levelTwo = [levelOne, levelOne];
		const copies = [levelTwo, levelTwo];
	`
	limits := DefaultLimits()
	limits.MaxValueNodes = 11
	doc, err := ParseWithLimits([]byte(input), limits)
	if err != nil {
		t.Fatal(err)
	}

	var target [][][]map[string]int
	err = doc.DecodeNamed("copies", &target)
	if err == nil || !strings.Contains(err.Error(), "value node limit exceeded") {
		t.Fatalf("typed DecodeNamed error = %v, want traversal node limit", err)
	}
	if !strings.HasPrefix(err.Error(), "tlps:") {
		t.Fatalf("typed DecodeNamed error = %v, want positioned error", err)
	}
}

func TestTypedReferenceExpansionAcrossStructFieldsAndMaps(t *testing.T) {
	input := `
		const base = { child: { value: 1 } };
		const values = { first: base, second: base };
	`
	limits := DefaultLimits()
	limits.MaxValueNodes = 6
	doc, err := ParseWithLimits([]byte(input), limits)
	if err != nil {
		t.Fatal(err)
	}

	type child struct {
		Value int `tlps:"value"`
	}
	type parent struct {
		Child child `tlps:"child"`
	}
	var target map[string]parent
	if err := doc.DecodeNamed("values", &target); err == nil || !strings.Contains(err.Error(), "value node limit exceeded") {
		t.Fatalf("typed map/struct Decode error = %v, want traversal node limit", err)
	}
}

func TestDecodeNamedHasIndependentTraversalBudget(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxValueNodes = 4
	doc, err := ParseWithLimits([]byte(`const base = { value: 1 }; const first = base; const second = base;`), limits)
	if err != nil {
		t.Fatal(err)
	}
	type value struct {
		Value int `tlps:"value"`
	}
	var selected value
	if err := doc.DecodeNamed("first", &selected); err != nil {
		t.Fatalf("DecodeNamed should have its own budget: %v", err)
	}
	var root map[string]value
	if err := doc.Decode(&root); err == nil || !strings.Contains(err.Error(), "value node limit exceeded") {
		t.Fatalf("aggregate Decode error = %v, want traversal node limit", err)
	}
}

func TestTypedAndGenericDepthLimitsUseExpandedReferences(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxDepth = 2
	doc, err := ParseWithLimits([]byte(`const base = { value: 1 }; const nested = [base];`), limits)
	if err != nil {
		t.Fatal(err)
	}
	var typed []map[string]int
	err = doc.DecodeNamed("nested", &typed)
	if err == nil || !strings.Contains(err.Error(), "maximum value depth exceeded") {
		t.Fatalf("typed depth error = %v, want depth limit", err)
	}
	var generic []any
	err = doc.DecodeNamed("nested", &generic)
	if err == nil || !strings.Contains(err.Error(), "maximum value depth exceeded") {
		t.Fatalf("generic depth error = %v, want depth limit", err)
	}
}

func TestTraversalBudgetDoesNotChargePointerOrInterfaceWrappers(t *testing.T) {
	limits := DefaultLimits()
	limits.MaxValueNodes = 1
	limits.MaxDepth = 1
	doc, err := ParseWithLimits([]byte(`const value = 1;`), limits)
	if err != nil {
		t.Fatal(err)
	}
	var typed ***int
	if err := doc.DecodeNamed("value", &typed); err != nil {
		t.Fatalf("pointer wrappers consumed value budget: %v", err)
	}
	if typed == nil || *typed == nil || **typed == nil || ***typed != 1 {
		t.Fatalf("decoded pointer chain = %#v, want 1", typed)
	}
	var generic any
	if err := doc.DecodeNamed("value", &generic); err != nil {
		t.Fatalf("interface wrapper consumed value budget: %v", err)
	}
	if generic != Number("1") {
		t.Fatalf("decoded interface = %#v, want Number(1)", generic)
	}
}

func TestIdentifierLimits(t *testing.T) {
	for _, test := range []struct {
		name  string
		input string
	}{
		{name: "const", input: `const verylong = 1;`},
		{name: "struct", input: `struct VeryLong { value = 1 }`},
		{name: "field", input: `struct Item { verylong = 1 }`},
	} {
		t.Run(test.name, func(t *testing.T) {
			limits := DefaultLimits()
			limits.MaxIdentifierBytes = 4
			_, err := ParseWithLimits([]byte(test.input), limits)
			if err == nil || !strings.Contains(err.Error(), "length exceeds configured limit") {
				t.Fatalf("ParseWithLimits error = %v, want identifier limit", err)
			}
			if !strings.HasPrefix(err.Error(), "tlps: 1:") {
				t.Fatalf("ParseWithLimits error = %v, want position", err)
			}
		})
	}
}

// TestParseFileWithLimitsExactAndOverLimit covers file parsing and its
// configured input boundary.
func TestParseFileWithLimitsExactAndOverLimit(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "config.tlps")
	data := []byte(`const value = 1;`)
	if err := os.WriteFile(path, data, 0600); err != nil {
		t.Fatal(err)
	}
	limits := DefaultLimits()
	limits.MaxInputBytes = int64(len(data))
	if _, err := ParseFileWithLimits(path, limits); err != nil {
		t.Fatalf("exact-limit file failed: %v", err)
	}
	limits.MaxInputBytes--
	if _, err := ParseFileWithLimits(path, limits); err == nil {
		t.Fatal("over-limit file should fail")
	}
	if _, err := ParseFileWithLimits(filepath.Join(dir, "missing.tlps"), DefaultLimits()); err == nil || !strings.HasPrefix(err.Error(), "tlps:") {
		t.Fatalf("missing file error = %v, want tlps prefix", err)
	}
}
