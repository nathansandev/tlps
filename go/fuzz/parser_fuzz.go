package fuzz

const parserCorpusDir = "../../tests/fixtures/fuzz/parser"

type fuzzNestedLeaf struct {
	Value float64 `tlps:"value"`
}

type fuzzNestedConfig struct {
	Nested map[string]fuzzNestedLeaf `tlps:"nested"`
}
