package tlps

import (
	"errors"
	"strings"
	"testing"
)

// This file contains centralized assertion helpers for the tlps test
// suite. Every test should funnel its error expectations through these
// helpers so the actual test bodies focus on the *what* of the case
// (input + expected behavior) and not on the *how* (Unmarshal boilerplate,
// error string scraping, etc.).
//
// The pattern is intentionally tiny:
//
//   - assertUnmarshalOK(t, input, &cfg)             // success, no error
//   - assertUnmarshalError(t, input, &cfg, sentinel) // expected sentinel
//   - assertPositionalError(t, input, &cfg)          // "tlps:line:col" prefix
//
// Tests that need to inspect the populated Go value just do so directly
// after a successful assertUnmarshalOK call.

// assertUnmarshalOK runs Unmarshal and fails the test on any error. Use it
// for happy-path cases where the interesting assertion is on the
// resulting Go value.
func assertUnmarshalOK(t *testing.T, input string, v any) {
	t.Helper()
	if err := Unmarshal([]byte(input), v); err != nil {
		t.Fatalf("Unmarshal(%q) returned unexpected error: %v", trim(input), err)
	}
}

// assertUnmarshalError runs Unmarshal and fails the test if it succeeds.
// When sentinel is non-nil, the test also fails if the returned error
// doesn't match (via errors.Is). This is the primary way tests should
// express "I expect a specific kind of failure".
func assertUnmarshalError(t *testing.T, input string, v any, sentinel error) error {
	t.Helper()
	err := Unmarshal([]byte(input), v)
	if err == nil {
		t.Fatalf("Unmarshal(%q) returned nil error, want one (sentinel=%v)",
			trim(input), sentinel)
	}
	if sentinel != nil && !errors.Is(err, sentinel) {
		t.Fatalf("Unmarshal(%q) error = %v, want errors.Is(_, %v) == true",
			trim(input), err, sentinel)
	}
	return err
}

// assertPositionalError asserts that an error from Unmarshal includes the
// standard "tlps:" prefix with a line:column position. Use it to verify
// that the decoder attached position info, not to test any specific
// category.
func assertPositionalError(t *testing.T, err error, mustContain ...string) {
	t.Helper()
	if err == nil {
		t.Fatal("expected positional error, got nil")
	}
	msg := err.Error()
	if !strings.HasPrefix(msg, "tlps:") {
		t.Errorf("error should start with 'tlps:', got: %s", msg)
	}
	// line:col is always two colons minimum
	if strings.Count(msg, ":") < 2 {
		t.Errorf("error should include line:col, got: %s", msg)
	}
	for _, sub := range mustContain {
		if !strings.Contains(msg, sub) {
			t.Errorf("error should contain %q, got: %s", sub, msg)
		}
	}
}

// trim is a small utility to keep error messages compact when the input
// is multi-line. We replace internal newlines so log lines stay readable.
func trim(s string) string {
	if i := strings.IndexByte(s, '\n'); i >= 0 {
		return strings.TrimSpace(s[:i]) + "..."
	}
	return strings.TrimSpace(s)
}
