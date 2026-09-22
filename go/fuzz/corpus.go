package fuzz

import (
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strings"
)

type corpusSeed struct {
	name string
	data string
}

func readCorpus(dir string) ([]corpusSeed, error) {
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil, err
	}
	seeds := make([]corpusSeed, 0, len(entries))
	for _, entry := range entries {
		if entry.IsDir() {
			return nil, fmt.Errorf("corpus entry %s is a directory", filepath.Join(dir, entry.Name()))
		}
		info, err := entry.Info()
		if err != nil {
			return nil, err
		}
		if !info.Mode().IsRegular() {
			return nil, fmt.Errorf("corpus entry %s is not a regular file", filepath.Join(dir, entry.Name()))
		}
		data, err := os.ReadFile(filepath.Join(dir, entry.Name()))
		if err != nil {
			return nil, err
		}
		seeds = append(seeds, corpusSeed{
			name: entry.Name(),
			data: strings.TrimSuffix(string(data), "\n"),
		})
	}
	sort.Slice(seeds, func(i, j int) bool { return seeds[i].name < seeds[j].name })
	return seeds, nil
}
