package fuzz

import (
	"bytes"
	"fmt"
	"reflect"
	"strings"

	tlps "github.com/nathansandev/tlps/go"
	"github.com/nathansandev/tlps/go/lexer"
)

func scanCorpusSeed(input string) ([]lexer.Token, error) {
	if len(input) > 4096 {
		return nil, nil
	}
	scanner := lexer.NewScannerString(input)
	tokens := make([]lexer.Token, 0)
	for count := 0; count < 10000; count++ {
		token := scanner.Next()
		tokens = append(tokens, token)
		if token.Kind == lexer.KindEOF {
			return tokens, nil
		}
	}
	return nil, fmt.Errorf("lexer did not reach EOF within replay budget")
}

func replayLexerSeed(input string) error {
	first, err := scanCorpusSeed(input)
	if err != nil {
		return err
	}
	if first == nil {
		return nil
	}
	second, err := scanCorpusSeed(input)
	if err != nil {
		return err
	}
	if !reflect.DeepEqual(first, second) {
		return fmt.Errorf("lexer replay is not deterministic")
	}
	if !bytes.Equal(lexer.Reconstruct(first), []byte(input)) {
		return fmt.Errorf("lexer replay did not preserve source bytes")
	}
	return nil
}

func replayParserSeed(input string) error {
	limits := fuzzSmokeLimits()
	first, firstErr := tlps.ParseWithLimits([]byte(input), limits)
	second, secondErr := tlps.ParseWithLimits([]byte(input), limits)
	if (firstErr == nil) != (secondErr == nil) {
		return fmt.Errorf("parser replay changed success status")
	}
	if firstErr != nil {
		if first != nil || second != nil {
			return fmt.Errorf("parser replay published a document with an error")
		}
		if diagnosticFingerprint(firstErr) != diagnosticFingerprint(secondErr) {
			return fmt.Errorf("parser replay changed its expected error")
		}
		return nil
	}
	if first == nil || second == nil {
		return fmt.Errorf("parser replay published a nil document")
	}
	boundaryLimits := limits
	boundaryLimits.MaxInputBytes = int64(len([]byte(input)))
	boundaryLimits.MaxTokens = len(lexer.Scan([]byte(input)))
	boundary, err := tlps.ParseWithLimits([]byte(input), boundaryLimits)
	if err != nil || boundary == nil {
		return fmt.Errorf("parser replay failed at exact input/token boundary: %v", err)
	}
	firstBytes, err := first.Marshal()
	if err != nil {
		return fmt.Errorf("marshal parsed corpus document: %w", err)
	}
	secondBytes, err := second.Marshal()
	if err != nil {
		return fmt.Errorf("marshal repeated corpus document: %w", err)
	}
	if !bytes.Equal(firstBytes, secondBytes) || !first.Equal(second) {
		return fmt.Errorf("parser replay changed document encoding or typed value")
	}
	reparsed, err := tlps.ParseWithLimits(firstBytes, limits)
	if err != nil {
		return fmt.Errorf("successful parser replay produced unparseable output: %w", err)
	}
	reparsedBytes, err := reparsed.Marshal()
	if err != nil || !bytes.Equal(firstBytes, reparsedBytes) || !first.Equal(reparsed) {
		return fmt.Errorf("parser replay output is not byte-idempotent")
	}

	var genericFirst map[string]any
	var genericSecond map[string]any
	firstDecodeErr := first.Decode(&genericFirst)
	secondDecodeErr := second.Decode(&genericSecond)
	if (firstDecodeErr == nil) != (secondDecodeErr == nil) {
		return fmt.Errorf("parser replay changed conversion success status")
	}
	if firstDecodeErr != nil && diagnosticFingerprint(firstDecodeErr) != diagnosticFingerprint(secondDecodeErr) {
		return fmt.Errorf("parser replay changed its expected conversion error")
	}
	var typedFirst fuzzNestedConfig
	var typedSecond fuzzNestedConfig
	firstTypedErr := first.Decode(&typedFirst)
	secondTypedErr := second.Decode(&typedSecond)
	if (firstTypedErr == nil) != (secondTypedErr == nil) {
		return fmt.Errorf("parser replay changed typed conversion success status")
	}
	if firstTypedErr != nil && diagnosticFingerprint(firstTypedErr) != diagnosticFingerprint(secondTypedErr) {
		return fmt.Errorf("parser replay changed its expected typed conversion error")
	}
	return nil
}

func replayMarshalSeed(number string) error {
	if len(number) > 4096 {
		return nil
	}
	value := map[string]any{
		"value": map[string]any{"number": tlps.Number(number)},
	}
	first, firstErr := tlps.Marshal(value)
	second, secondErr := tlps.Marshal(value)
	if (firstErr == nil) != (secondErr == nil) {
		return fmt.Errorf("marshal replay changed success status")
	}
	if firstErr != nil {
		if diagnosticFingerprint(firstErr) != diagnosticFingerprint(secondErr) {
			return fmt.Errorf("marshal replay changed its expected error")
		}
		return nil
	}
	if !bytes.Equal(first, second) {
		return fmt.Errorf("marshal replay is not byte-deterministic")
	}
	limits := fuzzSmokeLimits()
	limits.MaxInputBytes = int64(len(first))
	limits.MaxTokens = len(lexer.Scan(first))
	document, err := tlps.ParseWithLimits(first, limits)
	if err != nil {
		return fmt.Errorf("successful marshal replay produced unparseable output: %w", err)
	}
	reencoded, err := document.Marshal()
	if err != nil {
		return fmt.Errorf("re-encoding marshal corpus output: %w", err)
	}
	limits.MaxInputBytes = int64(len(reencoded))
	limits.MaxTokens = len(lexer.Scan(reencoded))
	reparsed, err := tlps.ParseWithLimits(reencoded, limits)
	if err != nil || !document.Equal(reparsed) {
		return fmt.Errorf("marshal corpus output changed typed document")
	}
	secondReencoded, err := reparsed.Marshal()
	if err != nil || !bytes.Equal(reencoded, secondReencoded) {
		return fmt.Errorf("marshal corpus document is not byte-idempotent")
	}
	return nil
}

func diagnosticFingerprint(err error) string {
	if err == nil {
		return ""
	}
	diagnostics := tlps.Diagnostics(err)
	if len(diagnostics) == 0 {
		return err.Error()
	}
	var result strings.Builder
	for _, diagnostic := range diagnostics {
		fmt.Fprintf(&result, "%s|%s|%s|%d:%d:%d:%d|%s|%s|%v;",
			diagnostic.Code,
			diagnostic.Phase,
			diagnostic.Path,
			diagnostic.PrimarySpan.Start.Offset,
			diagnostic.PrimarySpan.End.Offset,
			diagnostic.PrimarySpan.Start.Line,
			diagnostic.PrimarySpan.Start.Column,
			diagnostic.Origin,
			diagnostic.Message,
			diagnostic.Cause,
		)
	}
	return result.String()
}

func fuzzSmokeLimits() tlps.Limits {
	limits := tlps.DefaultLimits()
	limits.MaxInputBytes = 4096
	limits.MaxOutputBytes = 4096
	limits.MaxTokens = 4096
	limits.MaxDepth = 32
	limits.MaxDeclarations = 64
	limits.MaxMapEntries = 64
	limits.MaxArrayEntries = 64
	limits.MaxStringBytes = 1024
	limits.MaxValueNodes = 256
	return limits
}
