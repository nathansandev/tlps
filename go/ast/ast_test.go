package ast

import "testing"

func TestDeclKindString(t *testing.T) {
	cases := []struct {
		k    DeclKind
		want string
	}{
		{DeclConst, "const"},
		{DeclStruct, "struct"},
		{DeclType, "type"},
		{DeclEnum, "enum"},
		{DeclDefault, "default"},
		{DeclError, "error"},
		{DeclKind(255), "unknown"},
	}
	for _, tc := range cases {
		if got := tc.k.String(); got != tc.want {
			t.Fatalf("%v.String()=%q want %q", tc.k, got, tc.want)
		}
	}
}

func TestTypeKindString(t *testing.T) {
	cases := []struct {
		k    TypeKind
		want string
	}{
		{TypeName, "name"},
		{TypeConstructor, "constructor"},
		{TypeUnion, "union"},
		{TypeError, "error"},
		{TypeKind(255), "unknown"},
	}
	for _, tc := range cases {
		if got := tc.k.String(); got != tc.want {
			t.Fatalf("%v.String()=%q want %q", tc.k, got, tc.want)
		}
	}
}

func TestValueKindString(t *testing.T) {
	cases := []struct {
		k    ValueKind
		want string
	}{
		{ValueNull, "null"},
		{ValueBool, "bool"},
		{ValueString, "string"},
		{ValueNumber, "number"},
		{ValueRef, "ref"},
		{ValueArray, "array"},
		{ValueObject, "object"},
		{ValueStruct, "struct"},
		{ValueError, "error"},
		{ValueKind(255), "unknown"},
	}
	for _, tc := range cases {
		if got := tc.k.String(); got != tc.want {
			t.Fatalf("%v.String()=%q want %q", tc.k, got, tc.want)
		}
	}
}

func TestEntryKindString(t *testing.T) {
	cases := []struct {
		k    EntryKind
		want string
	}{
		{EntryObject, "object"},
		{EntryStruct, "struct"},
		{EntryError, "error"},
		{EntryKind(255), "unknown"},
	}
	for _, tc := range cases {
		if got := tc.k.String(); got != tc.want {
			t.Fatalf("%v.String()=%q want %q", tc.k, got, tc.want)
		}
	}
}
