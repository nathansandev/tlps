package tlps

import (
	"bytes"
	"errors"
	"io"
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

type shortWriteTestWriter struct {
	data  bytes.Buffer
	chunk int
}

func (w *shortWriteTestWriter) Write(p []byte) (int, error) {
	if w.chunk <= 0 {
		return 0, io.ErrShortWrite
	}
	if len(p) > w.chunk {
		p = p[:w.chunk]
	}
	return w.data.Write(p)
}

type zeroProgressTestWriter struct{}

func (zeroProgressTestWriter) Write([]byte) (int, error) { return 0, nil }

type failingTestWriter struct{ err error }

func (w failingTestWriter) Write([]byte) (int, error) { return 0, w.err }

type progressErrorTestWriter struct {
	data bytes.Buffer
	err  error
}

func (w *progressErrorTestWriter) Write(p []byte) (int, error) {
	if len(p) == 0 {
		return 0, w.err
	}
	n := len(p) / 2
	if n == 0 {
		n = 1
	}
	if _, err := w.data.Write(p[:n]); err != nil {
		return n, err
	}
	return n, w.err
}

type prefixThenErrorTestWriter struct {
	data   bytes.Buffer
	chunk  int
	writes int
	err    error
}

func (w *prefixThenErrorTestWriter) Write(p []byte) (int, error) {
	if w.writes > 0 {
		return 0, w.err
	}
	w.writes++
	if len(p) > w.chunk {
		p = p[:w.chunk]
	}
	return w.data.Write(p)
}

func TestEncoderStreamingHandlesShortWritesForValuesAndDocuments(t *testing.T) {
	value := BasicConfig{Host: "localhost", Port: 8080}
	valueBytes, err := Marshal(value)
	if err != nil {
		t.Fatal(err)
	}
	document, err := Parse([]byte("const host = \"localhost\"; const port = 8080;"))
	if err != nil {
		t.Fatal(err)
	}
	documentBytes, err := document.Marshal()
	if err != nil {
		t.Fatal(err)
	}
	tests := []struct {
		name string
		want []byte
		call func(*Encoder) error
	}{
		{name: "value", want: valueBytes, call: func(encoder *Encoder) error { return encoder.Encode(value) }},
		{name: "document", want: documentBytes, call: func(encoder *Encoder) error { return encoder.EncodeDocument(document) }},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			writer := &shortWriteTestWriter{chunk: 1}
			if err := test.call(NewEncoder(writer)); err != nil {
				t.Fatalf("short-write encode failed: %v", err)
			}
			if !bytes.Equal(writer.data.Bytes(), test.want) {
				t.Fatalf("short-write output = %q, want %q", writer.data.Bytes(), test.want)
			}
		})
	}
}

func TestEncoderStreamingRejectsZeroProgressForValuesAndDocuments(t *testing.T) {
	value := BasicConfig{Host: "localhost", Port: 8080}
	document, err := Parse([]byte("const host = \"localhost\"; const port = 8080;"))
	if err != nil {
		t.Fatal(err)
	}
	tests := []struct {
		name string
		call func(*Encoder) error
	}{
		{name: "value", call: func(encoder *Encoder) error { return encoder.Encode(value) }},
		{name: "document", call: func(encoder *Encoder) error { return encoder.EncodeDocument(document) }},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			err := test.call(NewEncoder(zeroProgressTestWriter{}))
			if err == nil || !errors.Is(err, io.ErrShortWrite) {
				t.Fatalf("zero-progress error = %v, want io.ErrShortWrite", err)
			}
			diagnostic, ok := DiagnosticOf(err)
			if !ok || diagnostic.Code != CodeWriter || diagnostic.Phase != PhaseEncoding {
				t.Fatalf("zero-progress diagnostic = %#v", diagnostic)
			}
		})
	}
}

func TestEncoderStreamingPropagatesWriterFailuresForValuesAndDocuments(t *testing.T) {
	value := BasicConfig{Host: "localhost", Port: 8080}
	document, err := Parse([]byte("const host = \"localhost\"; const port = 8080;"))
	if err != nil {
		t.Fatal(err)
	}
	sentinel := errors.New("writer failure")
	tests := []struct {
		name string
		call func(*Encoder) error
	}{
		{name: "value", call: func(encoder *Encoder) error { return encoder.Encode(value) }},
		{name: "document", call: func(encoder *Encoder) error { return encoder.EncodeDocument(document) }},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			err := test.call(NewEncoder(failingTestWriter{err: sentinel}))
			if err == nil || !errors.Is(err, sentinel) {
				t.Fatalf("writer error = %v, want sentinel", err)
			}
			diagnostic, ok := DiagnosticOf(err)
			if !ok || diagnostic.Code != CodeWriter || diagnostic.Phase != PhaseEncoding {
				t.Fatalf("writer diagnostic = %#v", diagnostic)
			}
		})
	}
}

func TestEncoderStreamingPreservesProgressPlusErrorForValuesAndDocuments(t *testing.T) {
	value := BasicConfig{Host: "localhost", Port: 8080}
	valueBytes, err := Marshal(value)
	if err != nil {
		t.Fatal(err)
	}
	document, err := Parse([]byte("const host = \"localhost\"; const port = 8080;"))
	if err != nil {
		t.Fatal(err)
	}
	documentBytes, err := document.Marshal()
	if err != nil {
		t.Fatal(err)
	}
	sentinel := errors.New("progress writer failure")
	tests := []struct {
		name string
		want []byte
		call func(*Encoder) error
	}{
		{name: "value", want: valueBytes, call: func(encoder *Encoder) error { return encoder.Encode(value) }},
		{name: "document", want: documentBytes, call: func(encoder *Encoder) error { return encoder.EncodeDocument(document) }},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			writer := &progressErrorTestWriter{err: sentinel}
			err := test.call(NewEncoder(writer))
			if err == nil || !errors.Is(err, sentinel) {
				t.Fatalf("progress-plus-error = %v, want sentinel", err)
			}
			if writer.data.Len() == 0 || writer.data.Len() >= len(test.want) {
				t.Fatalf("progress-plus-error wrote %d bytes, want a strict prefix of %d", writer.data.Len(), len(test.want))
			}
			if !bytes.Equal(writer.data.Bytes(), test.want[:writer.data.Len()]) {
				t.Fatalf("progress-plus-error prefix = %q, want %q", writer.data.Bytes(), test.want[:writer.data.Len()])
			}
		})
	}
}

func TestEncoderStreamingDocumentsNontransactionalPrefixes(t *testing.T) {
	value := BasicConfig{Host: "localhost", Port: 8080}
	valueBytes, err := Marshal(value)
	if err != nil {
		t.Fatal(err)
	}
	document, err := Parse([]byte("const host = \"localhost\"; const port = 8080;"))
	if err != nil {
		t.Fatal(err)
	}
	documentBytes, err := document.Marshal()
	if err != nil {
		t.Fatal(err)
	}
	sentinel := errors.New("prefix failure")
	tests := []struct {
		name string
		want []byte
		call func(*Encoder) error
	}{
		{name: "value", want: valueBytes, call: func(encoder *Encoder) error { return encoder.Encode(value) }},
		{name: "document", want: documentBytes, call: func(encoder *Encoder) error { return encoder.EncodeDocument(document) }},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			writer := &prefixThenErrorTestWriter{chunk: 3, err: sentinel}
			err := test.call(NewEncoder(writer))
			if err == nil || !errors.Is(err, sentinel) {
				t.Fatalf("nontransactional writer error = %v, want sentinel", err)
			}
			if writer.data.Len() == 0 || writer.data.Len() >= len(test.want) {
				t.Fatalf("nontransactional prefix length = %d, want between 1 and %d", writer.data.Len(), len(test.want)-1)
			}
			if !bytes.Equal(writer.data.Bytes(), test.want[:writer.data.Len()]) {
				t.Fatalf("nontransactional prefix = %q, want %q", writer.data.Bytes(), test.want[:writer.data.Len()])
			}
		})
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

func TestDocumentMarshalCanonicalStringsKeysAndDiscriminator(t *testing.T) {
	input := `type Strings = map<string>;
type Numbers = map<number>;
type Value = Strings | Numbers;
const text = "\u0000\b\f\n\r\t\"\\/\u001f café";
const object = {"$type": "Strings", "default": "reserved", "control\u0001": "line\n", plain: "ok"};
const value: Value = {"$type": "Strings", name: "edge"};`
	document, err := Parse([]byte(input))
	if err != nil {
		t.Fatal(err)
	}
	first, err := document.Marshal()
	if err != nil {
		t.Fatal(err)
	}
	expected := "type Strings = map<string>;\n" +
		"type Numbers = map<number>;\n" +
		"type Value = Strings | Numbers;\n" +
		"const text = \"\\u0000\\b\\f\\n\\r\\t\\\"\\\\/\\u001F café\";\n" +
		"const object = {\"$type\": \"Strings\", \"default\": \"reserved\", \"control\\x01\": \"line\\n\", plain: \"ok\"};\n" +
		"const value: Value = {\"$type\": \"Strings\", name: \"edge\"};\n"
	if string(first) != expected {
		t.Fatalf("canonical document =\n%s\nwant\n%s", first, expected)
	}
	reparsed, err := Parse(first)
	if err != nil {
		t.Fatal(err)
	}
	if !document.Equal(reparsed) {
		t.Fatal("canonical document changed typed semantic values")
	}
	second, err := reparsed.Marshal()
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(first, second) {
		t.Fatalf("canonical document is not byte-idempotent:\nfirst %q\nsecond %q", first, second)
	}
	value := reparsed.Value("value")
	if value.UnionDiscriminator() != "Strings" || value.FieldPresent("$type") {
		t.Fatalf("discriminator metadata was not separated from logical fields")
	}
}

func TestDocumentMarshalNilReturnsInvalidMarshalError(t *testing.T) {
	var document *Document
	if _, err := document.Marshal(); err == nil {
		t.Fatal("nil document Marshal should fail")
	}
	if _, err := document.MarshalIndent("", "    "); err == nil {
		t.Fatal("nil document MarshalIndent should fail")
	}
}

func TestMarshalValueFormattingRemainsSeparateFromDocumentCanonical(t *testing.T) {
	type config struct {
		Meta   map[string]any `tlps:"meta"`
		Values []int          `tlps:"values"`
	}
	value := config{
		Meta:   map[string]any{"plain": 1, "default": "reserved"},
		Values: []int{1, 2},
	}
	data, err := Marshal(value)
	if err != nil {
		t.Fatal(err)
	}
	expected := "const meta = {\n" +
		"    \"default\": \"reserved\",\n" +
		"    plain: 1\n" +
		"};\n" +
		"const values = [1, 2];\n"
	if string(data) != expected {
		t.Fatalf("Go-value encoding =\n%s\nwant\n%s", data, expected)
	}
	document, err := Parse(data)
	if err != nil {
		t.Fatal(err)
	}
	canonical, err := document.Marshal()
	if err != nil {
		t.Fatal(err)
	}
	canonicalExpected := "const meta = {\"default\": \"reserved\", plain: 1};\nconst values = [1, 2];\n"
	if string(canonical) != canonicalExpected {
		t.Fatalf("parsed-document encoding =\n%s\nwant\n%s", canonical, canonicalExpected)
	}
}

func TestMarshalWithLimitsCoversCollectionStringKeyAndNumberBoundaries(t *testing.T) {
	arrayValue := struct {
		Values []int `tlps:"values"`
	}{Values: []int{1, 2}}
	limits := DefaultLimits()
	limits.MaxArrayEntries = 2
	if _, err := MarshalWithLimits(arrayValue, limits); err != nil {
		t.Fatalf("array at exact boundary failed: %v", err)
	}
	limits.MaxArrayEntries = 1
	if _, err := MarshalWithLimits(arrayValue, limits); err == nil {
		t.Fatal("array boundary plus one was accepted")
	}

	mapValue := map[string]any{"first": 1, "second": 2}
	limits = DefaultLimits()
	limits.MaxMapEntries = 2
	if _, err := MarshalWithLimits(map[string]any{"value": mapValue}, limits); err != nil {
		t.Fatalf("map at exact boundary failed: %v", err)
	}
	limits.MaxMapEntries = 1
	if _, err := MarshalWithLimits(map[string]any{"value": mapValue}, limits); err == nil {
		t.Fatal("map boundary plus one was accepted")
	}

	limits = DefaultLimits()
	limits.MaxStringBytes = 3
	if _, err := MarshalWithLimits(map[string]any{"v": "abc"}, limits); err != nil {
		t.Fatalf("string at exact boundary failed: %v", err)
	}
	limits.MaxStringBytes = 2
	if _, err := MarshalWithLimits(map[string]any{"v": "abc"}, limits); err == nil {
		t.Fatal("string boundary plus one was accepted")
	}

	limits = DefaultLimits()
	limits.MaxKeyBytes = 5
	keyValue := map[string]any{"a": 1, "bcde": 2}
	if _, err := MarshalWithLimits(map[string]any{"value": keyValue}, limits); err != nil {
		t.Fatalf("key bytes at exact boundary failed: %v", err)
	}
	limits.MaxKeyBytes = 4
	if _, err := MarshalWithLimits(map[string]any{"value": keyValue}, limits); err == nil {
		t.Fatal("key byte boundary plus one was accepted")
	}

	limits = DefaultLimits()
	limits.MaxNumberDigits = 1
	if _, err := MarshalWithLimits(map[string]any{"value": Number("12")}, limits); err == nil {
		t.Fatal("number digit boundary plus one was accepted")
	}
}

func TestMarshalIndentWithLimitsChecksReindentedOutputBeforeAllocation(t *testing.T) {
	value := map[string]any{"value": map[string]any{"nested": 1}}
	data, err := Marshal(value)
	if err != nil {
		t.Fatal(err)
	}
	limits := DefaultLimits()
	limits.MaxOutputBytes = int64(len(data))
	if _, err := MarshalIndentWithLimits(value, "prefix", "  ", limits); err == nil {
		t.Fatal("reindented output beyond the boundary was accepted")
	}
}
