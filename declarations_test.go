package tlps

import (
	"errors"
	"testing"
)

func TestDeclarationRecordsAndTypes(t *testing.T) {
	doc, err := Parse([]byte(`
		type Port = uint16;
		struct Server { host: string = "localhost"; port: Port = 80 }
		enum Mode: string { dev = "dev"; prod = "prod" }
		const value: array<Port> = [80, 81,];
		const server = Server!{"host" = "edge", extra = true};
		default server;
	`))
	if err != nil {
		t.Fatal(err)
	}
	declarations := doc.Declarations()
	if len(declarations) != 6 {
		t.Fatalf("declarations = %d, want 6", len(declarations))
	}
	if declarations[0].Kind() != DeclarationType || declarations[1].Kind() != DeclarationStruct || declarations[2].Kind() != DeclarationEnum {
		t.Fatalf("declaration kinds = %v, %v, %v", declarations[0].Kind(), declarations[1].Kind(), declarations[2].Kind())
	}
	if got := doc.Schema().Lookup("Port").String(); got != "Port" {
		t.Fatalf("alias rendering = %q", got)
	}
	if got := declarations[3].DeclaredType().String(); got != "array<Port>" {
		t.Fatalf("declared type = %q", got)
	}
	if !doc.Value("server").IsForced() || !doc.Value("server").Child("extra").IsExtra() {
		t.Fatal("forced extra metadata was not retained")
	}
	if name, ok := doc.DefaultName(); !ok || name != "server" {
		t.Fatalf("default = %q, %v", name, ok)
	}

	if _, err := Parse([]byte(`const x: optional<string> = "x";`)); err == nil || !errors.Is(err, ErrInvalidOptional) {
		t.Fatalf("optional top-level const error = %v", err)
	}
	if _, err := Parse([]byte(`struct Config { optional: optional<string> = null }`)); err == nil || !errors.Is(err, ErrInvalidOptionalDefault) {
		t.Fatalf("optional default error = %v", err)
	}
	if _, err := Parse([]byte(`const x: string? = "x";`)); err == nil {
		t.Fatal("obsolete nullable suffix should be rejected")
	}
}
