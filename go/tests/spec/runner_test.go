package spec

import (
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"

	tlps "github.com/nathansandev/tlps/go"
)

// The runner is the authoritative layered-path contract test. It compares the
// public ParseWithLimits result with the checked-in values, error, output, and
// limits companions for every valid, invalid, canonical, and limits fixture.
func TestLayeredPipelineSharedSpecificationFixtures(t *testing.T) {
	_, sourceFile, _, ok := runtime.Caller(0)
	if !ok {
		t.Fatal("runtime.Caller failed")
	}
	root := filepath.Clean(filepath.Join(filepath.Dir(sourceFile), "..", "..", ".."))
	cases, err := discover(root)
	if err != nil {
		t.Fatal(err)
	}
	if len(cases) == 0 {
		t.Fatal("no shared specification fixtures discovered")
	}

	for _, fixture := range cases {
		fixture := fixture
		t.Run(string(fixture.category)+"/"+fixture.name, func(t *testing.T) {
			if err := run(fixture); err != nil {
				t.Fatal(err)
			}
		})
	}
}

func TestCompanionStem(t *testing.T) {
	tests := []struct {
		name     string
		fileName string
		wantStem string
		wantOK   bool
	}{
		{
			name:     "expected values companion maps to source stem",
			fileName: "host.expected.values",
			wantStem: "host",
			wantOK:   true,
		},
		{
			name:     "expected output companion maps to source stem",
			fileName: "host.expected.output",
			wantStem: "host",
			wantOK:   true,
		},
		{
			name:     "expected error companion maps to source stem",
			fileName: "host.expected.error",
			wantStem: "host",
			wantOK:   true,
		},
		{
			name:     "limits companion maps to source stem",
			fileName: "host.limits",
			wantStem: "host",
			wantOK:   true,
		},
		{
			name:     "stem keeps internal dots",
			fileName: "typed.collections.expected.values",
			wantStem: "typed.collections",
			wantOK:   true,
		},
		{
			name:     "bare suffix yields empty stem",
			fileName: ".expected.values",
			wantStem: "",
			wantOK:   true,
		},
		{
			name:     "legacy semantic companion rejected",
			fileName: "host.semantic",
			wantStem: "",
			wantOK:   false,
		},
		{
			name:     "legacy output companion rejected",
			fileName: "host.output",
			wantStem: "",
			wantOK:   false,
		},
		{
			name:     "legacy error companion rejected",
			fileName: "host.error",
			wantStem: "",
			wantOK:   false,
		},
		{
			name:     "unknown suffix rejected",
			fileName: "host.expected",
			wantStem: "",
			wantOK:   false,
		},
		{
			name:     "suffix not at end rejected",
			fileName: "host.expected.values.extra",
			wantStem: "",
			wantOK:   false,
		},
		{
			name:     "no suffix rejected",
			fileName: "host",
			wantStem: "",
			wantOK:   false,
		},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			stem, ok := companionStem(tt.fileName)
			if stem != tt.wantStem || ok != tt.wantOK {
				t.Errorf("companionStem(%q) = (%q, %v), want (%q, %v)", tt.fileName, stem, ok, tt.wantStem, tt.wantOK)
			}
		})
	}
}

func TestErrorCompanionRejectsUnsupportedFields(t *testing.T) {
	path := filepath.Join(t.TempDir(), "case.expected.error")
	data := []byte("category=invalid-discriminator\noffset=0\nline=1\ncolumn=1\nmessage=unstable\n")
	if err := os.WriteFile(path, data, 0o600); err != nil {
		t.Fatal(err)
	}
	if _, err := readExpectedError(path); err == nil {
		t.Fatal("readExpectedError accepted an unsupported field")
	}
}

func TestErrorCompanionReadsMachineDiagnosticFields(t *testing.T) {
	path := filepath.Join(t.TempDir(), "case.expected.error")
	data := []byte("category=duplicate-declaration\ncode=TLPS3001\nphase=resolution\noffset=4\nend_offset=8\nline=1\ncolumn=5\nend_line=1\nend_column=9\npath=/values/x\ncause=ErrDuplicateDeclaration\nrelated=[]\n")
	if err := os.WriteFile(path, data, 0o600); err != nil {
		t.Fatal(err)
	}
	expected, err := readExpectedError(path)
	if err != nil {
		t.Fatal(err)
	}
	if expected.code != "TLPS3001" || expected.phase != "resolution" || expected.path != "/values/x" || expected.cause != "ErrDuplicateDeclaration" || !expected.fields["related"] || expected.endOffset != 8 || expected.endLine != 1 || expected.endColumn != 9 {
		t.Fatalf("machine diagnostic expectation = %#v", expected)
	}
}

func TestParseLimitsAcceptsEveryPublicField(t *testing.T) {
	path := filepath.Join(t.TempDir(), "case.limits")
	data := strings.Join([]string{
		"max_input_bytes=1",
		"max_output_bytes=2",
		"max_tokens=3",
		"max_depth=4",
		"max_type_depth=5",
		"max_type_nodes=6",
		"max_declarations=7",
		"max_identifier_bytes=8",
		"max_struct_fields=9",
		"max_map_entries=10",
		"max_array_entries=11",
		"max_string_bytes=12",
		"max_key_bytes=13",
		"max_value_nodes=14",
		"max_enum_members=15",
		"max_union_branches=16",
		"max_total_struct_fields=17",
		"max_total_enum_members=18",
		"max_total_union_branches=19",
		"max_total_array_entries=20",
		"max_total_map_entries=21",
		"max_const_reference_work=22",
		"max_validation_work=23",
		"max_union_work=24",
		"max_diagnostics=25",
		"max_related_spans=26",
		"max_conversion_nodes=27",
		"max_number_digits=28",
		"max_number_exponent=29",
	}, "\n")
	if err := os.WriteFile(path, []byte(data), 0o600); err != nil {
		t.Fatal(err)
	}
	got, err := parseLimits(path, tlps.DefaultLimits())
	if err != nil {
		t.Fatal(err)
	}
	if got.MaxInputBytes != 1 || got.MaxOutputBytes != 2 || got.MaxTokens != 3 || got.MaxDepth != 4 || got.MaxTypeDepth != 5 || got.MaxTypeNodes != 6 || got.MaxDeclarations != 7 || got.MaxIdentifierBytes != 8 || got.MaxStructFields != 9 || got.MaxMapEntries != 10 || got.MaxArrayEntries != 11 || got.MaxStringBytes != 12 || got.MaxKeyBytes != 13 || got.MaxValueNodes != 14 || got.MaxEnumMembers != 15 || got.MaxUnionBranches != 16 || got.MaxTotalStructFields != 17 || got.MaxTotalEnumMembers != 18 || got.MaxTotalUnionBranches != 19 || got.MaxTotalArrayEntries != 20 || got.MaxTotalMapEntries != 21 || got.MaxConstReferenceWork != 22 || got.MaxValidationWork != 23 || got.MaxUnionWork != 24 || got.MaxDiagnostics != 25 || got.MaxRelatedSpans != 26 || got.MaxConversionNodes != 27 || got.MaxNumberDigits != 28 || got.MaxNumberExponent != 29 {
		t.Fatalf("parsed public limits = %#v", got)
	}

	for _, alias := range []string{"max_reference_work=31", "max_diagnostic_records=32"} {
		aliasPath := filepath.Join(t.TempDir(), "alias.limits")
		if err := os.WriteFile(aliasPath, []byte(alias), 0o600); err != nil {
			t.Fatal(err)
		}
		aliased, err := parseLimits(aliasPath, tlps.DefaultLimits())
		if err != nil {
			t.Fatal(err)
		}
		if strings.HasPrefix(alias, "max_reference") && (aliased.MaxReferenceWork != 31 || aliased.MaxConstReferenceWork != 31) {
			t.Fatalf("reference alias = %#v", aliased)
		}
		if strings.HasPrefix(alias, "max_diagnostic") && (aliased.MaxDiagnosticRecords != 32 || aliased.MaxDiagnostics != 32) {
			t.Fatalf("diagnostic alias = %#v", aliased)
		}
	}
}

func TestParseLimitsRejectsMalformedNegativeDuplicateAndAmbiguousEntries(t *testing.T) {
	cases := []string{
		"unknown=1",
		"max_depth=1\nmax_depth=2",
		"max_const_reference_work=1\nmax_reference_work=2",
		"max_depth=not-a-number",
		"max_depth=-1",
		"max_depth=9223372036854775808",
	}
	for _, data := range cases {
		t.Run(strings.ReplaceAll(data, "\n", "+"), func(t *testing.T) {
			path := filepath.Join(t.TempDir(), "case.limits")
			if err := os.WriteFile(path, []byte(data), 0o600); err != nil {
				t.Fatal(err)
			}
			if _, err := parseLimits(path, tlps.DefaultLimits()); err == nil {
				t.Fatalf("parseLimits accepted %q", data)
			}
		})
	}
}

func TestLimitCompanionsRequireOneResultAndRejectOutput(t *testing.T) {
	dir := t.TempDir()
	base := filepath.Join(dir, "case")
	for _, path := range []string{base + ".tlps", base + ".limits", base + ".expected.values", base + ".expected.error", base + ".expected.output"} {
		if err := os.WriteFile(path, []byte(""), 0o600); err != nil {
			t.Fatal(err)
		}
	}
	fixture := testCase{category: limits, name: "case", source: base + ".tlps", limits: base + ".limits", expectedValues: base + ".expected.values", expectedError: base + ".expected.error", expectedOutput: base + ".expected.output"}
	if err := validateCompanionFiles(fixture); err == nil {
		t.Fatal("limit fixture with both result companions and output was accepted")
	}
	if err := os.Remove(base + ".expected.error"); err != nil {
		t.Fatal(err)
	}
	if err := validateCompanionFiles(fixture); err == nil {
		t.Fatal("limit fixture with output companion was accepted")
	}
}

func TestDiscoverRequiresEveryFixtureCompanion(t *testing.T) {
	root := t.TempDir()
	for _, category := range categories {
		if err := os.MkdirAll(filepath.Join(root, "tests", "fixtures", "spec", string(category)), 0o700); err != nil {
			t.Fatal(err)
		}
	}

	validDir := filepath.Join(root, "tests", "fixtures", "spec", string(valid))
	if err := os.WriteFile(filepath.Join(validDir, "orphan.expected.values"), []byte(""), 0o600); err != nil {
		t.Fatal(err)
	}
	if _, err := discover(root); err == nil {
		t.Fatal("discover accepted a companion without a source")
	}
	if err := os.Remove(filepath.Join(validDir, "orphan.expected.values")); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(validDir, "case.tlps"), []byte(""), 0o600); err != nil {
		t.Fatal(err)
	}
	if _, err := discover(root); err == nil {
		t.Fatal("discover accepted a source without its required companion")
	}
	if err := os.WriteFile(filepath.Join(validDir, "case.expected.values"), []byte(""), 0o600); err != nil {
		t.Fatal(err)
	}

	invalidDir := filepath.Join(root, "tests", "fixtures", "spec", string(invalid))
	if err := os.WriteFile(filepath.Join(invalidDir, "case.tlps"), []byte(""), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(invalidDir, "case.expected.error"), []byte(""), 0o600); err != nil {
		t.Fatal(err)
	}

	canonicalDir := filepath.Join(root, "tests", "fixtures", "spec", string(canonical))
	if err := os.WriteFile(filepath.Join(canonicalDir, "case.tlps"), []byte(""), 0o600); err != nil {
		t.Fatal(err)
	}
	for _, suffix := range []string{".expected.values", ".expected.output"} {
		if err := os.WriteFile(filepath.Join(canonicalDir, "case"+suffix), []byte(""), 0o600); err != nil {
			t.Fatal(err)
		}
	}

	limitsDir := filepath.Join(root, "tests", "fixtures", "spec", string(limits))
	if err := os.WriteFile(filepath.Join(limitsDir, "case.tlps"), []byte(""), 0o600); err != nil {
		t.Fatal(err)
	}
	for _, suffix := range []string{".limits", ".expected.error"} {
		if err := os.WriteFile(filepath.Join(limitsDir, "case"+suffix), []byte(""), 0o600); err != nil {
			t.Fatal(err)
		}
	}

	cases, err := discover(root)
	if err != nil {
		t.Fatalf("discover rejected complete companion set: %v", err)
	}
	if len(cases) != 4 {
		t.Fatalf("discover returned %d cases, want 4", len(cases))
	}
}

func TestDiscoverRejectsUnsupportedOrNonFileCompanions(t *testing.T) {
	root := t.TempDir()
	for _, category := range categories {
		if err := os.MkdirAll(filepath.Join(root, "tests", "fixtures", "spec", string(category)), 0o700); err != nil {
			t.Fatal(err)
		}
	}
	directory := filepath.Join(root, "tests", "fixtures", "spec", string(valid))
	if err := os.WriteFile(filepath.Join(directory, "case.tlps"), []byte(""), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(directory, "case.expected.values"), []byte(""), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(directory, "case.semantic"), []byte(""), 0o600); err != nil {
		t.Fatal(err)
	}
	if _, err := discover(root); err == nil {
		t.Fatal("discover silently accepted an unsupported companion")
	}
	if err := os.Remove(filepath.Join(directory, "case.semantic")); err != nil {
		t.Fatal(err)
	}
	if err := os.Remove(filepath.Join(directory, "case.expected.values")); err != nil {
		t.Fatal(err)
	}
	if err := os.Mkdir(filepath.Join(directory, "case.expected.values"), 0o700); err != nil {
		t.Fatal(err)
	}
	if _, err := discover(root); err == nil {
		t.Fatal("discover accepted a directory as a companion")
	}
}

func TestCanonicalReplayComparesTypedAndOriginMetadata(t *testing.T) {
	withReference, err := tlps.Parse([]byte("const base = 1; const copy = base;"))
	if err != nil {
		t.Fatal(err)
	}
	withoutReference, err := tlps.Parse([]byte("const base = 1; const copy = 1;"))
	if err != nil {
		t.Fatal(err)
	}
	if err := compareDocumentSemantics(withReference, withoutReference); err == nil {
		t.Fatal("canonical semantic comparison ignored reference origin metadata")
	}
}

func TestSemanticRecordsCarryAcceptedDiscriminatorStatus(t *testing.T) {
	document, err := tlps.Parse([]byte(`type Strings = map<string>; type Numbers = map<number>; type Value = Strings | Numbers; const value: Value = {"$type": "Strings", name: "edge"};`))
	if err != nil {
		t.Fatal(err)
	}
	records, err := semanticRecords(document)
	if err != nil {
		t.Fatal(err)
	}
	var schemaData map[string]any
	var valueData map[string]any
	for _, record := range records {
		if record.path == "/types/Value" {
			schemaData, _ = record.data.(map[string]any)
		}
		if record.path == "/values/value" {
			valueData, _ = record.data.(map[string]any)
		}
	}
	if schemaData["contract_version"] != discriminatorVersion || schemaData["discriminator_required"] != true || schemaData["discriminator_key"] != "$type" {
		t.Fatalf("discriminator schema status = %#v", schemaData)
	}
	if valueData["contract_version"] != discriminatorVersion || valueData["discriminator_key"] != "$type" || valueData["selected_branch"] != "Strings" {
		t.Fatalf("discriminator value status = %#v", valueData)
	}
}
