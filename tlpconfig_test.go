package tlpconfig

import (
	"bytes"
	"os"
	"strings"
	"testing"
)

type BasicConfig struct {
	Host    string  `tlpc:"host"`
	Port    int     `tlpc:"port"`
	Enabled bool    `tlpc:"enabled"`
	Version float64 `tlpc:"version"`
}

func TestUnmarshalBasicTypes(t *testing.T) {
	input := []byte(`
		const host = "localhost";
		const port = 8080;
		const enabled = true;
		const version = 1.2;
	`)

	var config BasicConfig
	err := Unmarshal(input, &config)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if config.Host != "localhost" {
		t.Errorf("Host = %q, want %q", config.Host, "localhost")
	}
	if config.Port != 8080 {
		t.Errorf("Port = %d, want %d", config.Port, 8080)
	}
	if config.Enabled != true {
		t.Errorf("Enabled = %v, want %v", config.Enabled, true)
	}
	if config.Version != 1.2 {
		t.Errorf("Version = %f, want %f", config.Version, 1.2)
	}
}

func TestUnmarshalWithoutSemicolons(t *testing.T) {
	input := []byte(`
		const host = "localhost"
		const port = 8080
	`)

	var config BasicConfig
	err := Unmarshal(input, &config)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if config.Host != "localhost" {
		t.Errorf("Host = %q, want %q", config.Host, "localhost")
	}
	if config.Port != 8080 {
		t.Errorf("Port = %d, want %d", config.Port, 8080)
	}
}

func TestUnmarshalArrays(t *testing.T) {
	t.Run("int array", func(t *testing.T) {
		input := []byte(`const ports = [8080, 8081, 8082];`)

		var cfg struct {
			Ports []int `tlpc:"ports"`
		}

		err := Unmarshal(input, &cfg)
		if err != nil {
			t.Fatalf("Unmarshal failed: %v", err)
		}

		if len(cfg.Ports) != 3 {
			t.Fatalf("Ports length = %d, want 3", len(cfg.Ports))
		}

		expected := []int{8080, 8081, 8082}
		for i, v := range expected {
			if cfg.Ports[i] != v {
				t.Errorf("Ports[%d] = %d, want %d", i, cfg.Ports[i], v)
			}
		}
	})

	t.Run("string array", func(t *testing.T) {
		input := []byte(`const hosts = ["localhost", "127.0.0.1"];`)

		var cfg struct {
			Hosts []string `tlpc:"hosts"`
		}

		err := Unmarshal(input, &cfg)
		if err != nil {
			t.Fatalf("Unmarshal failed: %v", err)
		}

		if len(cfg.Hosts) != 2 {
			t.Fatalf("Hosts length = %d, want 2", len(cfg.Hosts))
		}
	})

	t.Run("empty array", func(t *testing.T) {
		input := []byte(`const items = [];`)

		var cfg struct {
			Items []string `tlpc:"items"`
		}

		err := Unmarshal(input, &cfg)
		if err != nil {
			t.Fatalf("Unmarshal failed: %v", err)
		}

		if cfg.Items == nil {
			t.Fatal("Items should not be nil")
		}
		if len(cfg.Items) != 0 {
			t.Errorf("Items length = %d, want 0", len(cfg.Items))
		}
	})

	t.Run("nested array", func(t *testing.T) {
		input := []byte(`const matrix = [[1, 2], [3, 4]];`)

		var cfg struct {
			Matrix [][]int `tlpc:"matrix"`
		}

		err := Unmarshal(input, &cfg)
		if err != nil {
			t.Fatalf("Unmarshal failed: %v", err)
		}

		if len(cfg.Matrix) != 2 {
			t.Fatalf("Matrix length = %d, want 2", len(cfg.Matrix))
		}
		if len(cfg.Matrix[0]) != 2 {
			t.Errorf("Matrix[0] length = %d, want 2", len(cfg.Matrix[0]))
		}
	})
}

func TestUnmarshalNestedObjects(t *testing.T) {
	input := []byte(`
		const server = {
			host: "localhost",
			port: 8080
		};
	`)

	var cfg struct {
		Server struct {
			Host string `tlpc:"host"`
			Port int    `tlpc:"port"`
		} `tlpc:"server"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Server.Host != "localhost" {
		t.Errorf("Server.Host = %q, want %q", cfg.Server.Host, "localhost")
	}
	if cfg.Server.Port != 8080 {
		t.Errorf("Server.Port = %d, want %d", cfg.Server.Port, 8080)
	}
}

func TestUnmarshalDeeplyNestedObjects(t *testing.T) {
	input := []byte(`
		const server = {
			host: "localhost",
			port: 8080,
			tls: {
				enabled: true,
				cert: "/path/to/cert"
			}
		};
	`)

	type TLSConfig struct {
		Enabled bool   `tlpc:"enabled"`
		Cert    string `tlpc:"cert"`
	}
	type ServerConfig struct {
		Host string    `tlpc:"host"`
		Port int       `tlpc:"port"`
		TLS  TLSConfig `tlpc:"tls"`
	}
	type Config struct {
		Server ServerConfig `tlpc:"server"`
	}

	var cfg Config
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Server.Host != "localhost" {
		t.Errorf("Server.Host = %q", cfg.Server.Host)
	}
	if cfg.Server.Port != 8080 {
		t.Errorf("Server.Port = %d", cfg.Server.Port)
	}
	if !cfg.Server.TLS.Enabled {
		t.Error("Server.TLS.Enabled should be true")
	}
	if cfg.Server.TLS.Cert != "/path/to/cert" {
		t.Errorf("Server.TLS.Cert = %q", cfg.Server.TLS.Cert)
	}
}

func TestUnmarshalToMap(t *testing.T) {
	input := []byte(`
		const host = "localhost";
		const port = 8080;
	`)

	var cfg map[string]any
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal to map failed: %v", err)
	}

	if cfg["host"] != "localhost" {
		t.Errorf("cfg[host] = %v, want localhost", cfg["host"])
	}
	// Port will be float64 because map value type is any
	if port, ok := cfg["port"].(float64); !ok || port != 8080 {
		t.Errorf("cfg[port] = %v, want 8080", cfg["port"])
	}
}

func TestUnmarshalNull(t *testing.T) {
	input := []byte(`const value = null;`)

	var cfg struct {
		Value *string `tlpc:"value"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Value != nil {
		t.Errorf("Value should be nil, got %v", cfg.Value)
	}
}

func TestUnmarshalObjectWithArrayValue(t *testing.T) {
	input := []byte(`
		const config = {
			server: {
				host: "localhost",
				features: ["auth", "logging"]
			}
		};
	`)

	var cfg struct {
		Config struct {
			Server struct {
				Host     string   `tlpc:"host"`
				Features []string `tlpc:"features"`
			} `tlpc:"server"`
		} `tlpc:"config"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if len(cfg.Config.Server.Features) != 2 {
		t.Fatalf("Features length = %d, want 2", len(cfg.Config.Server.Features))
	}
	if cfg.Config.Server.Features[0] != "auth" {
		t.Errorf("Features[0] = %q, want %q", cfg.Config.Server.Features[0], "auth")
	}
}

func TestUnmarshalTypeMismatch(t *testing.T) {
	input := []byte(`const port = "not a number";`)

	var cfg struct {
		Port int `tlpc:"port"`
	}

	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Error("expected error for type mismatch")
	}
}

func TestUnmarshalInvalidSyntax(t *testing.T) {
	input := []byte(`const x = ;`)

	var cfg struct{}

	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Error("expected error for invalid syntax")
	}
}

func TestUnmarshalNonPointer(t *testing.T) {
	var cfg struct{}
	err := Unmarshal([]byte(`const x = 1;`), cfg)
	if err == nil {
		t.Error("expected error for non-pointer argument")
	}
}

func TestUnmarshalNilPointer(t *testing.T) {
	var cfg *struct{}
	err := Unmarshal([]byte(`const x = 1;`), cfg)
	if err == nil {
		t.Error("expected error for nil pointer")
	}
}

// --- Marshal Tests ---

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
		Ports []int `tlpc:"ports"`
	}{
		Ports: []int{8080, 8081, 8082},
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
		Host string `tlpc:"host"`
		Port int    `tlpc:"port"`
	}
	type Config struct {
		Server ServerConfig `tlpc:"server"`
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
		t.Errorf("expected object in output, got:\n%s", string(output))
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
		"port": 8080,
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

// --- Round Trip Tests ---

func TestRoundTripBasic(t *testing.T) {
	original := BasicConfig{
		Host:    "localhost",
		Port:    8080,
		Enabled: true,
		Version: 1.2,
	}

	// Marshal
	data, err := Marshal(original)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	// Unmarshal
	var decoded BasicConfig
	err = Unmarshal(data, &decoded)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	// Verify
	if decoded.Host != original.Host {
		t.Errorf("Host = %q, want %q", decoded.Host, original.Host)
	}
	if decoded.Port != original.Port {
		t.Errorf("Port = %d, want %d", decoded.Port, original.Port)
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
		Ports []int `tlpc:"ports"`
	}

	original := Config{Ports: []int{8080, 8081, 8082}}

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
			t.Errorf("Ports[%d] = %d, want %d", i, decoded.Ports[i], v)
		}
	}
}

// --- Decoder / Encoder Tests ---

func TestDecoder(t *testing.T) {
	input := `const host = "localhost"; const port = 8080;`
	decoder := NewDecoder(strings.NewReader(input))

	var cfg struct {
		Host string `tlpc:"host"`
		Port int    `tlpc:"port"`
	}

	err := decoder.Decode(&cfg)
	if err != nil {
		t.Fatalf("Decoder.Decode failed: %v", err)
	}

	if cfg.Host != "localhost" {
		t.Errorf("Host = %q, want localhost", cfg.Host)
	}
	if cfg.Port != 8080 {
		t.Errorf("Port = %d, want 8080", cfg.Port)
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
}

// --- UnmarshalFile Tests ---

func TestUnmarshalFile(t *testing.T) {
	content := `const host = "localhost"; const port = 8080;`
	tmpfile, err := os.CreateTemp("", "config*.tlp")
	if err != nil {
		t.Fatal(err)
	}
	defer os.Remove(tmpfile.Name())

	if _, err := tmpfile.WriteString(content); err != nil {
		t.Fatal(err)
	}
	tmpfile.Close()

	var cfg struct {
		Host string `tlpc:"host"`
		Port int    `tlpc:"port"`
	}

	err = UnmarshalFile(tmpfile.Name(), &cfg)
	if err != nil {
		t.Fatalf("UnmarshalFile failed: %v", err)
	}

	if cfg.Host != "localhost" {
		t.Errorf("Host = %q, want localhost", cfg.Host)
	}
	if cfg.Port != 8080 {
		t.Errorf("Port = %d, want 8080", cfg.Port)
	}
}

func TestUnmarshalFileNotFound(t *testing.T) {
	var cfg struct{}
	err := UnmarshalFile("/nonexistent/file.tlp", &cfg)
	if err == nil {
		t.Error("expected error for non-existent file")
	}
}

// --- Unicode Tests ---

func TestUnmarshalUnicodeIdentifiers(t *testing.T) {
	input := []byte(`
		const 🚀_port = 9000;
		const 用户数量 = 100;
	`)

	var cfg map[string]any
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal with Unicode identifiers failed: %v", err)
	}

	if cfg["🚀_port"] != float64(9000) {
		t.Errorf("🚀_port = %v, want 9000", cfg["🚀_port"])
	}
	if cfg["用户数量"] != float64(100) {
		t.Errorf("用户数量 = %v, want 100", cfg["用户数量"])
	}
}

// --- Error Path Tests ---

func TestUnmarshalRejectsExpressions(t *testing.T) {
	tests := []struct {
		name  string
		input string
	}{
		{"identifier value", `const x = y;`},
		{"missing value", `const x = ;`},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			var cfg map[string]any
			err := Unmarshal([]byte(tt.input), &cfg)
			if err == nil {
				t.Error("expected error for expression input")
			}
		})
	}
}

func TestUnmarshalDuplicateConst(t *testing.T) {
	input := []byte(`
		const x = 1;
		const x = 2;
	`)

	var cfg map[string]any
	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Error("expected error for duplicate const declarations")
	}
}

// --- Edge Case Tests ---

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

func TestUnmarshalOnlyComments(t *testing.T) {
	input := []byte(`
		// this is a comment
		// another comment
	`)
	var cfg map[string]any
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("comments-only input should not error, got: %v", err)
	}
	if len(cfg) != 0 {
		t.Errorf("expected empty map, got %v", cfg)
	}
}

func TestUnmarshalLargeInt(t *testing.T) {
	input := []byte(`const big = 999999999999;`)

	var cfg struct {
		Big int64 `tlpc:"big"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("large int failed: %v", err)
	}
	if cfg.Big != 999999999999 {
		t.Errorf("Big = %d, want 999999999999", cfg.Big)
	}
}

func TestUnmarshalUintField(t *testing.T) {
	input := []byte(`const port = 8080;`)

	var cfg struct {
		Port uint `tlpc:"port"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("uint field failed: %v", err)
	}
	if cfg.Port != 8080 {
		t.Errorf("Port = %d, want 8080", cfg.Port)
	}
}

func TestUnmarshalFloatString(t *testing.T) {
	// "1.0" parsed into an int field should work via float fallback
	input := []byte(`const count = 10.0;`)

	var cfg struct {
		Count int `tlpc:"count"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("float-to-int field failed: %v", err)
	}
	if cfg.Count != 10 {
		t.Errorf("Count = %d, want 10", cfg.Count)
	}
}

func TestUnmarshalScientificNotation(t *testing.T) {
	input := []byte(`const large = 1e6;`)

	var cfg struct {
		Large int `tlpc:"large"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("scientific notation failed: %v", err)
	}
	if cfg.Large != 1000000 {
		t.Errorf("Large = %d, want 1000000", cfg.Large)
	}
}

func TestUnmarshalEmptyArrayIntoFixedArray(t *testing.T) {
	input := []byte(`const items = [];`)

	var cfg struct {
		Items [3]string `tlpc:"items"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("empty array into fixed array failed: %v", err)
	}
	// All elements should be zero values
	for i, v := range cfg.Items {
		if v != "" {
			t.Errorf("Items[%d] = %q, want empty", i, v)
		}
	}
}

func TestUnmarshalArrayOverflowFixedArray(t *testing.T) {
	input := []byte(`const items = [1, 2, 3, 4, 5];`)

	var cfg struct {
		Items [3]int `tlpc:"items"`
	}
	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Error("expected error when array exceeds fixed-length capacity")
	}
}

func TestUnmarshalReturnStatement(t *testing.T) {
	input := []byte(`
		const defaults = { host: "0.0.0.0", port: 80 };
		const production = { host: "example.com", port: 443 };
		return production;
	`)

	var cfg struct {
		Host string `tlpc:"host"`
		Port int    `tlpc:"port"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("return statement failed: %v", err)
	}
	if cfg.Host != "example.com" {
		t.Errorf("Host = %q, want %q", cfg.Host, "example.com")
	}
	if cfg.Port != 443 {
		t.Errorf("Port = %d, want 443", cfg.Port)
	}
}

func TestUnmarshalReturnNonObject(t *testing.T) {
	input := []byte(`
		const x = 42;
		return x;
	`)

	var cfg struct {
		X int `tlpc:"x"`
	}
	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Error("expected error when return target is not an object")
	}
}

func TestUnmarshalReturnUnknown(t *testing.T) {
	input := []byte(`
		const x = 1;
		return nonexistent;
	`)

	var cfg struct{}
	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Error("expected error when return target does not exist")
	}
}

func TestUnmarshalUnknownConstIgnored(t *testing.T) {
	input := []byte(`
		const known = "value";
		const unknown_field = 99;
	`)

	var cfg struct {
		Known string `tlpc:"known"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("unknown const should be ignored, got: %v", err)
	}
	if cfg.Known != "value" {
		t.Errorf("Known = %q, want %q", cfg.Known, "value")
	}
}

func TestUnmarshalStructEmbedding(t *testing.T) {
	type Inner struct {
		Host string `tlpc:"host"`
	}
	type Outer struct {
		Inner
		Port int `tlpc:"port"`
	}

	input := []byte(`
		const host = "localhost";
		const port = 8080;
	`)

	var cfg Outer
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("struct embedding failed: %v", err)
	}
	if cfg.Host != "localhost" {
		t.Errorf("Host = %q, want %q", cfg.Host, "localhost")
	}
	if cfg.Port != 8080 {
		t.Errorf("Port = %d, want 8080", cfg.Port)
	}
}

func TestMarshalNilPointer(t *testing.T) {
	cfg := struct {
		Name *string `tlpc:"name"`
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

func TestRoundTripWithNull(t *testing.T) {
	original := struct {
		Name *string `tlpc:"name"`
	}{
		Name: nil,
	}

	data, err := Marshal(original)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	var decoded struct {
		Name *string `tlpc:"name"`
	}
	err = Unmarshal(data, &decoded)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}
	if decoded.Name != nil {
		t.Errorf("Name should be nil, got %v", decoded.Name)
	}
}
