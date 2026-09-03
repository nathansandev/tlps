package fuzz

import (
	"os"
	"path/filepath"
	"strings"
)

func readTextCorpus(dir string) ([]string, error) {
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil, err
	}
	values := make([]string, 0, len(entries))
	for _, entry := range entries {
		if entry.IsDir() {
			continue
		}
		data, err := os.ReadFile(filepath.Join(dir, entry.Name()))
		if err != nil {
			return nil, err
		}
		values = append(values, strings.TrimSuffix(string(data), "\n"))
	}
	return values, nil
}
