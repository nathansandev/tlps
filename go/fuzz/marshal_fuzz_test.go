package fuzz

import (
	"testing"
)

func FuzzMarshalNumbersAndContainers(f *testing.F) {
	seeds, err := readCorpus(marshalCorpusDir)
	if err != nil {
		f.Fatal(err)
	}
	for _, seed := range seeds {
		f.Add(seed.data)
	}
	f.Fuzz(func(t *testing.T, number string) {
		if err := replayMarshalSeed(number); err != nil {
			t.Fatal(err)
		}
	})
}
