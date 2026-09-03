package fuzz

import (
	"testing"

	tlps "github.com/nathansandev/tlps/go"
)

func FuzzMarshalNumbersAndContainers(f *testing.F) {
	seeds, err := readTextCorpus(marshalCorpusDir)
	if err != nil {
		f.Fatal(err)
	}
	for _, seed := range seeds {
		f.Add(seed)
	}
	f.Fuzz(func(t *testing.T, number string) {
		if len(number) > 4096 {
			return
		}
		data, err := tlps.Marshal(map[string]any{
			"value": map[string]any{
				"number": tlps.Number(number),
			},
		})
		if err == nil {
			if _, err := tlps.Parse(data); err != nil {
				t.Fatalf("successful Marshal produced unparseable TLPS: %v", err)
			}
		}
	})
}
