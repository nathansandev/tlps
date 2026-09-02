package tlps

import (
	"bytes"
	"math"
	"strconv"
	"strings"
	"testing"
)

// BasicConfig is shared by the public API and Go-value marshaling tests.
type BasicConfig struct {
	Host    string  `tlps:"host"`
	Port    float64 `tlps:"port"`
	Enabled bool    `tlps:"enabled"`
	Version float64 `tlps:"version"`
}

// TestUnmarshalEmptyInput covers the public byte-slice entry point for an
// empty document.
func TestUnmarshalEmptyInput(t *testing.T) {
	var cfg map[string]any
	err := Unmarshal([]byte(""), &cfg)
	if err != nil {
		t.Fatalf("empty input should not error, got: %v", err)
	}
	if len(cfg) != 0 {
		t.Errorf("expected empty map, got %v", cfg)
	}
}

func TestMarshalBasicTypes(t *testing.T) {
	config := BasicConfig{
		Host:    "localhost",
		Port:    8080,
		Enabled: true,
		Version: 1.2,
	}

	output, err := Marshal(config)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	expected := `const host = "localhost";
const port = 8080;
const enabled = true;
const version = 1.2;
`

	if string(output) != expected {
		t.Errorf("Marshal output =\n%s\nwant\n%s", string(output), expected)
	}
}

func TestMarshalPointer(t *testing.T) {
	config := &BasicConfig{
		Host: "localhost",
		Port: 8080,
	}

	output, err := Marshal(config)
	if err != nil {
		t.Fatalf("Marshal pointer failed: %v", err)
	}

	if !strings.Contains(string(output), `const host = "localhost"`) {
		t.Errorf("expected host in output, got:\n%s", string(output))
	}
	if !strings.Contains(string(output), "const port = 8080") {
		t.Errorf("expected port in output, got:\n%s", string(output))
	}
}

func TestMarshalSlice(t *testing.T) {
	cfg := struct {
		Ports []float64 `tlps:"ports"`
	}{
		Ports: []float64{8080, 8081, 8082},
	}

	output, err := Marshal(cfg)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	expected := "const ports = [8080, 8081, 8082];\n"
	if string(output) != expected {
		t.Errorf("Marshal output =\n%s\nwant\n%s", string(output), expected)
	}
}

func TestMarshalNestedStruct(t *testing.T) {
	type ServerConfig struct {
		Host string  `tlps:"host"`
		Port float64 `tlps:"port"`
	}
	type Config struct {
		Server ServerConfig `tlps:"server"`
	}

	cfg := Config{
		Server: ServerConfig{
			Host: "localhost",
			Port: 8080,
		},
	}

	output, err := Marshal(cfg)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	if !strings.Contains(string(output), "const server = {") {
		t.Errorf("expected map in output, got:\n%s", string(output))
	}
	if !strings.Contains(string(output), `host: "localhost"`) {
		t.Errorf("expected host in output, got:\n%s", string(output))
	}
	if !strings.Contains(string(output), "port: 8080") {
		t.Errorf("expected port in output, got:\n%s", string(output))
	}
}

func TestMarshalMap(t *testing.T) {
	cfg := map[string]any{
		"host": "localhost",
		"port": 8080.0,
	}

	output, err := Marshal(cfg)
	if err != nil {
		t.Fatalf("Marshal map failed: %v", err)
	}

	if !strings.Contains(string(output), `const host = "localhost"`) {
		t.Errorf("expected host in output, got:\n%s", string(output))
	}
	if !strings.Contains(string(output), "const port = 8080") {
		t.Errorf("expected port in output, got:\n%s", string(output))
	}
}

func TestMarshalNullPointer(t *testing.T) {
	cfg := struct {
		Name *string `tlps:"name"`
	}{
		Name: nil,
	}

	output, err := Marshal(cfg)
	if err != nil {
		t.Fatalf("Marshal nil pointer failed: %v", err)
	}
	if !strings.Contains(string(output), "const name = null;") {
		t.Errorf("expected null output for nil pointer, got:\n%s", string(output))
	}
}

func TestRoundTripBasic(t *testing.T) {
	original := BasicConfig{
		Host:    "localhost",
		Port:    8080,
		Enabled: true,
		Version: 1.2,
	}

	data, err := Marshal(original)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	var decoded BasicConfig
	err = Unmarshal(data, &decoded)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if decoded.Host != original.Host {
		t.Errorf("Host = %q, want %q", decoded.Host, original.Host)
	}
	if decoded.Port != original.Port {
		t.Errorf("Port = %f, want %f", decoded.Port, original.Port)
	}
	if decoded.Enabled != original.Enabled {
		t.Errorf("Enabled = %v, want %v", decoded.Enabled, original.Enabled)
	}
	if decoded.Version != original.Version {
		t.Errorf("Version = %f, want %f", decoded.Version, original.Version)
	}
}

func TestRoundTripWithArrays(t *testing.T) {
	type Config struct {
		Ports []float64 `tlps:"ports"`
	}

	original := Config{Ports: []float64{8080, 8081, 8082}}

	data, err := Marshal(original)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	var decoded Config
	err = Unmarshal(data, &decoded)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if len(decoded.Ports) != len(original.Ports) {
		t.Fatalf("Ports length = %d, want %d", len(decoded.Ports), len(original.Ports))
	}

	for i, v := range original.Ports {
		if decoded.Ports[i] != v {
			t.Errorf("Ports[%d] = %f, want %f", i, decoded.Ports[i], v)
		}
	}
}

func TestRoundTripWithNull(t *testing.T) {
	original := struct {
		Name *string `tlps:"name"`
	}{
		Name: nil,
	}

	data, err := Marshal(original)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	var decoded struct {
		Name *string `tlps:"name"`
	}
	err = Unmarshal(data, &decoded)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}
	if decoded.Name != nil {
		t.Errorf("Name should be nil, got %v", decoded.Name)
	}
}

func TestRoundTripWithNonNullPointer(t *testing.T) {
	name := "Alice"
	original := struct {
		Name *string `tlps:"name"`
	}{
		Name: &name,
	}

	data, err := Marshal(original)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	var decoded struct {
		Name *string `tlps:"name"`
	}
	err = Unmarshal(data, &decoded)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}
	if decoded.Name == nil {
		t.Errorf("Name should not be nil")
	} else if *decoded.Name != "Alice" {
		t.Errorf("Name = %q, want %q", *decoded.Name, "Alice")
	}
}

func TestEncoder(t *testing.T) {
	cfg := BasicConfig{
		Host: "localhost",
		Port: 8080,
	}

	var buf bytes.Buffer
	encoder := NewEncoder(&buf)

	err := encoder.Encode(cfg)
	if err != nil {
		t.Fatalf("Encoder.Encode failed: %v", err)
	}

	output := buf.String()
	if !strings.Contains(output, `const host = "localhost"`) {
		t.Errorf("expected host in output, got:\n%s", output)
	}

	buf.Reset()
	encoder.SetIndent("", "  ")
	if err := encoder.Encode(map[string]any{"meta": map[string]any{"host": "localhost"}}); err != nil {
		t.Fatalf("indented Encoder.Encode failed: %v", err)
	}
	if !strings.Contains(buf.String(), "  host:") {
		t.Errorf("expected configured indentation, got:\n%s", buf.String())
	}
}

func TestMarshalRejectsHyphenatedTopLevelKeys(t *testing.T) {
	original := map[string]any{
		"lib-a": map[string]any{
			"version": "1.0.0",
		},
		"web-framework": map[string]any{
			"version": "2.0.0",
		},
	}

	if _, err := Marshal(original); err == nil {
		t.Fatal("Marshal should reject hyphenated top-level const names")
	}
}

func TestMarshalRejectsHyphenatedTopLevelStructField(t *testing.T) {
	type Config struct {
		LibA         map[string]any `tlps:"lib-a"`
		WebFramework map[string]any `tlps:"web-framework"`
	}

	cfg := Config{
		LibA:         map[string]any{"version": "1.0.0"},
		WebFramework: map[string]any{"version": "2.0.0"},
	}

	if _, err := Marshal(cfg); err == nil {
		t.Fatal("Marshal should reject hyphenated top-level struct field names")
	}
}

func TestLowerCamelCaseNaming(t *testing.T) {
	for _, test := range []struct {
		input string
		want  string
	}{
		{input: "LibrariesDirectory", want: "librariesDirectory"},
		{input: "WorkspaceRoot", want: "workspaceRoot"},
		{input: "URL", want: "url"},
		{input: "HTTPServer", want: "httpServer"},
		{input: "ÜberConfig", want: "überConfig"},
		{input: "API2Server", want: "api2Server"},
	} {
		t.Run(test.input, func(t *testing.T) {
			if got := lowerCamelCase(test.input); got != test.want {
				t.Fatalf("lowerCamelCase(%q) = %q, want %q", test.input, got, test.want)
			}
		})
	}
}

func TestLowerCamelCaseMarshalAndDecode(t *testing.T) {
	type config struct {
		LibrariesDirectory string
		WorkspaceRoot      string
		URL                string
		HTTPServer         string
	}
	want := config{
		LibrariesDirectory: "libraries",
		WorkspaceRoot:      "workspace",
		URL:                "url",
		HTTPServer:         "server",
	}
	data, err := Marshal(want)
	if err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"librariesDirectory", "workspaceRoot", "url", "httpServer"} {
		if !strings.Contains(string(data), "const "+name+" =") {
			t.Fatalf("marshal output missing %q:\n%s", name, data)
		}
	}
	var got config
	if err := Unmarshal(data, &got); err != nil {
		t.Fatal(err)
	}
	if got != want {
		t.Fatalf("decoded config = %#v, want %#v", got, want)
	}
}

func TestExplicitTagTakesPrecedenceOverGeneratedName(t *testing.T) {
	type config struct {
		URL        string `tlps:"httpServer"`
		HTTPServer string
	}
	var got config
	if err := Unmarshal([]byte(`const httpServer = "tagged";`), &got); err != nil {
		t.Fatal(err)
	}
	if got.URL != "tagged" || got.HTTPServer != "" {
		t.Fatalf("tag precedence result = %#v", got)
	}
}

func TestMarshalSafetyContract(t *testing.T) {
	if _, err := Marshal(map[string]any{"bad-name": 1}); err == nil {
		t.Fatal("invalid top-level const name should be rejected")
	}
	data, err := Marshal(map[string]any{
		"config": map[string]any{"lib-a": "ok", "default": "reserved"},
	})
	if err != nil {
		t.Fatal(err)
	}
	output := string(data)
	if !strings.Contains(output, `"lib-a": "ok"`) || !strings.Contains(output, `"default": "reserved"`) {
		t.Fatalf("invalid nested keys were not quoted:\n%s", output)
	}
	if _, err := Parse(data); err != nil {
		t.Fatalf("safe marshal output is not parseable: %v", err)
	}
	if _, err := Marshal(map[string]any{"value": Number("1e+")}); err == nil {
		t.Fatal("invalid public Number should be rejected")
	}
	if _, err := Marshal(map[string]any{"value": math.NaN()}); err == nil {
		t.Fatal("NaN should be rejected")
	}
	if _, err := Marshal(map[string]any{"value": map[int]string{1: "no"}}); err == nil {
		t.Fatal("non-string nested map keys should be rejected")
	}
	value := float32(1.234567)
	data, err = Marshal(map[string]any{"value": value})
	if err != nil {
		t.Fatal(err)
	}
	want := "const value = " + strconv.FormatFloat(float64(value), 'f', -1, 32) + ";\n"
	if string(data) != want {
		t.Fatalf("float32 output = %q, want %q", data, want)
	}
}

func TestNumberFieldRoundTripsThroughMarshal(t *testing.T) {
	type config struct {
		Value Number `tlps:"value"`
	}
	want := config{Value: Number("1_000")}
	data, err := Marshal(want)
	if err != nil {
		t.Fatal(err)
	}
	var got config
	if err := Unmarshal(data, &got); err != nil {
		t.Fatal(err)
	}
	if got != want {
		t.Fatalf("decoded config = %#v, want %#v", got, want)
	}
	if err := Unmarshal([]byte(`const value = "not a number";`), &got); err == nil {
		t.Fatal("string literal should not decode into Number")
	}
}

func TestMarshalRejectsGeneratedNameCollisions(t *testing.T) {
	type config struct {
		URL string
		Url string
	}
	if _, err := Marshal(config{}); err == nil {
		t.Fatal("duplicate generated top-level names should be rejected")
	}

	type nested struct {
		URL string
		Url string
	}
	if _, err := Marshal(map[string]any{"config": nested{}}); err == nil {
		t.Fatal("duplicate generated nested keys should be rejected")
	}
}

func TestMarshalAnonymousFieldsAreStructural(t *testing.T) {
	type Base struct {
		Host string `tlps:"host"`
	}
	type Config struct {
		Base
		Port int `tlps:"port"`
	}

	value := Config{Base: Base{Host: "localhost"}, Port: 8080}
	data, err := Marshal(value)
	if err != nil {
		t.Fatal(err)
	}
	output := string(data)
	if !strings.Contains(output, "const base = {") || !strings.Contains(output, `host: "localhost"`) || !strings.Contains(output, "const port = 8080;") {
		t.Fatalf("top-level anonymous field shape is wrong:\n%s", output)
	}

	nested := struct {
		Config Config `tlps:"config"`
	}{Config: value}
	data, err = Marshal(nested)
	if err != nil {
		t.Fatal(err)
	}
	output = string(data)
	if !strings.Contains(output, "const config = {") || !strings.Contains(output, "base: {") || !strings.Contains(output, "port: 8080") {
		t.Fatalf("nested anonymous field shape is wrong:\n%s", output)
	}
}

func TestMarshalRejectsCyclesButAllowsSharedValues(t *testing.T) {
	type Node struct {
		Next *Node `tlps:"next"`
	}
	node := &Node{}
	node.Next = node
	if _, err := Marshal(struct {
		Node *Node `tlps:"node"`
	}{Node: node}); err == nil || err.Error() != "tlps: cannot marshal cyclic value" {
		t.Fatalf("pointer cycle error = %v", err)
	}

	mapCycle := make(map[string]any)
	mapCycle["self"] = mapCycle
	if _, err := Marshal(mapCycle); err == nil || err.Error() != "tlps: cannot marshal cyclic value" {
		t.Fatalf("map cycle error = %v", err)
	}

	sliceCycle := make([]any, 1)
	sliceCycle[0] = sliceCycle
	if _, err := Marshal(struct {
		Values []any `tlps:"values"`
	}{Values: sliceCycle}); err == nil || err.Error() != "tlps: cannot marshal cyclic value" {
		t.Fatalf("slice/interface cycle error = %v", err)
	}

	type Shared struct {
		Value string `tlps:"value"`
	}
	shared := &Shared{Value: "same"}
	sharedRoot := struct {
		First  *Shared `tlps:"first"`
		Second *Shared `tlps:"second"`
	}{First: shared, Second: shared}
	if _, err := Marshal(sharedRoot); err != nil {
		t.Fatalf("shared pointer value should be allowed: %v", err)
	}

	if _, err := Marshal(map[string]any{
		"first":  map[string]any{"value": "same"},
		"second": map[string]any{"value": "same"},
	}); err != nil {
		t.Fatalf("repeated acyclic map values should be allowed: %v", err)
	}

	sharedSlice := []any{"same"}
	if _, err := Marshal(struct {
		First  []any `tlps:"first"`
		Second []any `tlps:"second"`
	}{First: sharedSlice, Second: sharedSlice}); err != nil {
		t.Fatalf("repeated acyclic slice values should be allowed: %v", err)
	}
}
