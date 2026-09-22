package fuzz

import (
	"testing"
)

func FuzzLexer(f *testing.F) {
	seeds, err := readCorpus(lexerCorpusDir)
	if err != nil {
		f.Fatal(err)
	}
	for _, seed := range seeds {
		f.Add(seed.data)
	}
	f.Fuzz(func(t *testing.T, input string) {
		if err := replayLexerSeed(input); err != nil {
			t.Fatal(err)
		}
	})
}
