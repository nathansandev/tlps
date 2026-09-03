package fuzz

import (
	"testing"

	"github.com/nathansandev/tlps/go/lexer"
	"github.com/nathansandev/tlps/go/token"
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
		l := lexer.New(input)
		for i := 0; i < 10000; i++ {
			if l.NextToken().Type == token.EOF {
				return
			}
		}
	})
}
