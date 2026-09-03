package fuzz

import (
	"testing"

	tlps "github.com/nathansandev/tlps/go"
)

func FuzzParseLimitsAndReferences(f *testing.F) {
	seeds, err := readTextCorpus(parserCorpusDir)
	if err != nil {
		f.Fatal(err)
	}
	for _, seed := range seeds {
		f.Add(seed)
	}
	f.Fuzz(func(t *testing.T, input string) {
		limits := tlps.DefaultLimits()
		limits.MaxInputBytes = 4096
		limits.MaxDepth = 32
		limits.MaxDeclarations = 64
		limits.MaxMapEntries = 64
		limits.MaxArrayEntries = 64
		limits.MaxStringBytes = 1024
		limits.MaxValueNodes = 256
		doc, err := tlps.ParseWithLimits([]byte(input), limits)
		if err != nil || doc == nil {
			return
		}
		var value map[string]any
		_ = doc.Decode(&value)
		var typed fuzzNestedConfig
		_ = doc.Decode(&typed)
	})
}
