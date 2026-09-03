package spec

import (
	"path/filepath"
	"runtime"
	"testing"
)

func TestSharedSpecificationFixtures(t *testing.T) {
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
