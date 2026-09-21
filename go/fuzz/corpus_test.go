package fuzz

import (
	"testing"

	tlps "github.com/nathansandev/tlps/go"
	"github.com/nathansandev/tlps/go/lexer"
)

func TestSharedCorpusSmoke(t *testing.T) {
	tests := []struct {
		name  string
		dir   string
		check func(string)
	}{
		{
			name: "lexer",
			dir:  lexerCorpusDir,
			check: func(input string) {
				scanner := lexer.NewScannerString(input)
				for i := 0; i < 10000; i++ {
					if scanner.Next().Kind == lexer.KindEOF {
						return
					}
				}
			},
		},
		{
			name: "parser",
			dir:  parserCorpusDir,
			check: func(input string) {
				_, _ = tlps.ParseWithLimits([]byte(input), fuzzSmokeLimits())
			},
		},
		{
			name: "marshal",
			dir:  marshalCorpusDir,
			check: func(number string) {
				_, _ = tlps.Marshal(map[string]any{
					"value": map[string]any{"number": tlps.Number(number)},
				})
			},
		},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			seeds, err := readTextCorpus(test.dir)
			if err != nil {
				t.Fatal(err)
			}
			if len(seeds) == 0 {
				t.Fatal("shared corpus is empty")
			}
			for _, seed := range seeds {
				test.check(seed)
			}
		})
	}
}

func fuzzSmokeLimits() tlps.Limits {
	limits := tlps.DefaultLimits()
	limits.MaxInputBytes = 4096
	limits.MaxDepth = 32
	limits.MaxDeclarations = 64
	limits.MaxMapEntries = 64
	limits.MaxArrayEntries = 64
	limits.MaxStringBytes = 1024
	limits.MaxValueNodes = 256
	return limits
}
