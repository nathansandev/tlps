package spec

import (
	"path/filepath"
	"runtime"
	"testing"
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
