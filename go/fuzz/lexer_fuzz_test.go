package fuzz

import (
	"testing"

	"github.com/nathansandev/tlps/go/lexer"
)

func FuzzLexer(f *testing.F) {
	seeds, err := readTextCorpus(lexerCorpusDir)
	if err != nil {
		f.Fatal(err)
	}
	for _, seed := range seeds {
		f.Add(seed)
	}
	f.Fuzz(func(t *testing.T, input string) {
		scanner := lexer.NewScannerString(input)
		for i := 0; i < 10000; i++ {
			if scanner.Next().Kind == lexer.KindEOF {
				return
			}
		}
	})
}
