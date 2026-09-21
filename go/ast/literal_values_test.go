package ast

import (
	"strings"
	"testing"
)

func TestCookStringLiteral(t *testing.T) {
	cases := []struct {
		raw    string
		cooked string
		errSub string
	}{
		{`"abc"`, "abc", ""},
		{`""`, "", ""},
		{`"\n\t\"\\\/\b\f\r"`, "\n\t\"\\/\b\f\r", ""},
		{`"\x41"`, "A", ""},
		{`"\u263a"`, "☺", ""},
		{`"\u263A"`, "☺", ""},
		{`"\U0001F600"`, "😀", ""},
		{`"\q"`, "", "unknown escape"},
		{`"\uD800"`, "", "Unicode scalar"},
		{`"\U00110000"`, "", "Unicode scalar"},
		{`"\xZZ"`, "", "invalid numeric"},
		{`"\u12"`, "", "truncated numeric"},
		{`"\`, "", "truncated escape"},
		{`"`, "", "unterminated"},
		{`open`, "", "opening quote"},
		{"", "", "empty string lexeme"},
		{"\"\x01\"", "", "control character"},
	}
	for _, tc := range cases {
		t.Run(shortName(tc.raw), func(t *testing.T) {
			got, errMsg := cookStringLiteral(tc.raw)
			if tc.errSub == "" {
				if errMsg != "" {
					t.Fatalf("raw=%q unexpected err %q", tc.raw, errMsg)
				}
				if got != tc.cooked {
					t.Fatalf("raw=%q cooked=%q want %q", tc.raw, got, tc.cooked)
				}
				return
			}
			if !strings.Contains(errMsg, tc.errSub) {
				t.Fatalf("raw=%q err=%q want substring %q", tc.raw, errMsg, tc.errSub)
			}
		})
	}
}

func TestCookStringLiteralRetainsPartialOnError(t *testing.T) {
	// Prefix before the bad escape is retained for diagnostics context.
	got, errMsg := cookStringLiteral(`"ab\q"`)
	if errMsg == "" || !strings.Contains(errMsg, "unknown escape") {
		t.Fatalf("err=%q", errMsg)
	}
	if got != "ab" {
		t.Fatalf("partial cooked=%q want ab", got)
	}
}
