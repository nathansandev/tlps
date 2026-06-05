package tlps

import (
	"bytes"
	"os"
	"strings"
	"testing"
)

// BasicConfig uses float64 for all number types to match TulipScript's number type.
type BasicConfig struct {
	Host    string  `tlps:"host"`
	Port    float64 `tlps:"port"`
	Enabled bool    `tlps:"enabled"`
	Version float64 `tlps:"version"`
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
	if config.Port != 8080.0 {
		t.Errorf("Port = %f, want %f", config.Port, 8080.0)
	}
	if config.Enabled != true {
		t.Errorf("Enabled = %v, want %v", config.Enabled, true)
	}
	if config.Version != 1.2 {
		t.Errorf("Version = %f, want %f", config.Version, 1.2)
	}
}

func TestUnmarshalNullableTypes(t *testing.T) {
	input := []byte(`
		const name = null;
		const port = 8080;
		const enabled = null;
	`)

	type Config struct {
		Name     *string  `tlps:"name"`
		Port     *float64 `tlps:"port"`
		Enabled  *bool    `tlps:"enabled"`
		Required  string   `tlps:"required"`
	}

	var cfg Config
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	// Null values should be nil pointers
	if cfg.Name != nil {
		t.Errorf("Name should be nil, got %v", cfg.Name)
	}
	if cfg.Enabled != nil {
		t.Errorf("Enabled should be nil, got %v", cfg.Enabled)
	}

	// Non-null values should be non-nil pointers
	if cfg.Port == nil {
		t.Errorf("Port should not be nil")
	} else if *cfg.Port != 8080 {
		t.Errorf("Port = %f, want %f", *cfg.Port, 8080.0)
	}

	// Missing required field should use zero value
	if cfg.Required != "" {
		t.Errorf("Required should be empty string, got %q", cfg.Required)
	}
}

func TestUnmarshalStrictNumberType(t *testing.T) {
	input := []byte(`const port = 8080;`)

	// Using int field should fail with clear error
	var cfg struct {
		Port int `tlps:"port"`
	}

	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Fatal("expected error for int field, got nil")
	}

	// Verify the error message is helpful
	errMsg := err.Error()
	if !strings.Contains(errMsg, "float64") {
		t.Errorf("error should mention float64: %s", errMsg)
	}
	if !strings.Contains(errMsg, "use float64 instead") {
		t.Errorf("error should suggest using float64: %s", errMsg)
	}
}

func TestUnmarshalNumberIntoFloat32(t *testing.T) {
	input := []byte(`const value = 3.14;`)

	var cfg struct {
		Value float32 `tlps:"value"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Value != 3.14 {
		t.Errorf("Value = %f, want %f", cfg.Value, 3.14)
	}
}

func TestUnmarshalNegativeNumbers(t *testing.T) {
	input := []byte(`
		const temp = -10.5;
		const offset = -42;
	`)

	var cfg struct {
		Temp    float64 `tlps:"temp"`
		Offset  float64 `tlps:"offset"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Temp != -10.5 {
		t.Errorf("Temp = %f, want %f", cfg.Temp, -10.5)
	}
	if cfg.Offset != -42 {
		t.Errorf("Offset = %f, want %f", cfg.Offset, -42.0)
	}
}

func TestUnmarshalWithSemicolons(t *testing.T) {
	input := []byte(`
		const host = "localhost";
		const port = 8080;
	`)

	var cfg BasicConfig
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Host != "localhost" {
		t.Errorf("Host = %q, want %q", cfg.Host, "localhost")
	}
	if cfg.Port != 8080 {
		t.Errorf("Port = %f, want %f", cfg.Port, 8080.0)
	}
}

func TestUnmarshalWithoutSemicolons(t *testing.T) {
	input := []byte(`
		const host = "localhost"
		const port = 8080
	`)

	var cfg BasicConfig
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Host != "localhost" {
		t.Errorf("Host = %q, want %q", cfg.Host, "localhost")
	}
	if cfg.Port != 8080 {
		t.Errorf("Port = %f, want %f", cfg.Port, 8080.0)
	}
}

func TestUnmarshalArrays(t *testing.T) {
	t.Run("float64 array", func(t *testing.T) {
		input := []byte(`const ports = [8080, 8081, 8082];`)

		var cfg struct {
			Ports []float64 `tlps:"ports"`
		}

		err := Unmarshal(input, &cfg)
		if err != nil {
			t.Fatalf("Unmarshal failed: %v", err)
		}

		if len(cfg.Ports) != 3 {
			t.Fatalf("Ports length = %d, want 3", len(cfg.Ports))
		}

		expected := []float64{8080, 8081, 8082}
		for i, v := range expected {
			if cfg.Ports[i] != v {
				t.Errorf("Ports[%d] = %f, want %f", i, cfg.Ports[i], v)
			}
		}
	})

	t.Run("string array", func(t *testing.T) {
		input := []byte(`const hosts = ["localhost", "127.0.0.1"];`)

		var cfg struct {
			Hosts []string `tlps:"hosts"`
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
			Items []string `tlps:"items"`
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
			Matrix [][]float64 `tlps:"matrix"`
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

func TestUnmarshalNestedMaps(t *testing.T) {
	input := []byte(`
		const server = {
			host: "localhost",
			port: 8080
		};
	`)

	var cfg struct {
		Server struct {
			Host string  `tlps:"host"`
			Port float64 `tlps:"port"`
		} `tlps:"server"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Server.Host != "localhost" {
		t.Errorf("Server.Host = %q, want %q", cfg.Server.Host, "localhost")
	}
	if cfg.Server.Port != 8080 {
		t.Errorf("Server.Port = %f, want %f", cfg.Server.Port, 8080.0)
	}
}

func TestUnmarshalDeeplyNestedMaps(t *testing.T) {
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
		Enabled bool   `tlps:"enabled"`
		Cert    string `tlps:"cert"`
	}
	type ServerConfig struct {
		Host string    `tlps:"host"`
		Port float64   `tlps:"port"`
		TLS  TLSConfig `tlps:"tls"`
	}
	type Config struct {
		Server ServerConfig `tlps:"server"`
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
		t.Errorf("Server.Port = %f", cfg.Server.Port)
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
		Value *string `tlps:"value"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Value != nil {
		t.Errorf("Value should be nil, got %v", cfg.Value)
	}
}

func TestUnmarshalNullToNonPointer(t *testing.T) {
	input := []byte(`const value = null;`)

	var cfg struct {
		Value string `tlps:"value"`
	}

	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Fatal("expected error for null assignment to non-pointer")
	}

	errMsg := err.Error()
	if !strings.Contains(errMsg, "null") {
		t.Errorf("error should mention null: %s", errMsg)
	}
	if !strings.Contains(errMsg, "pointer") {
		t.Errorf("error should suggest using pointer: %s", errMsg)
	}
}

func TestUnmarshalMapWithArrayValue(t *testing.T) {
	input := []byte(`
		const config = {
			server: {
				host: "localhost",
				ports: [8080, 8081]
			}
		};
	`)

	var cfg struct {
		Config struct {
			Server struct {
				Host  string    `tlps:"host"`
				Ports []float64 `tlps:"ports"`
			} `tlps:"server"`
		} `tlps:"config"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if len(cfg.Config.Server.Ports) != 2 {
		t.Fatalf("Ports length = %d, want 2", len(cfg.Config.Server.Ports))
	}
	if cfg.Config.Server.Ports[0] != 8080 {
		t.Errorf("Ports[0] = %f, want %f", cfg.Config.Server.Ports[0], 8080.0)
	}
}

func TestUnmarshalTypeMismatch(t *testing.T) {
	input := []byte(`const port = "not a number";`)

	var cfg struct {
		Port float64 `tlps:"port"`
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
		"port": 8080.0,  // Use float64 literal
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

// --- Decoder / Encoder Tests ---

func TestDecoder(t *testing.T) {
	input := `const host = "localhost"; const port = 8080;`
	decoder := NewDecoder(strings.NewReader(input))

	var cfg struct {
		Host string  `tlps:"host"`
		Port float64 `tlps:"port"`
	}

	err := decoder.Decode(&cfg)
	if err != nil {
		t.Fatalf("Decoder.Decode failed: %v", err)
	}

	if cfg.Host != "localhost" {
		t.Errorf("Host = %q, want localhost", cfg.Host)
	}
	if cfg.Port != 8080 {
		t.Errorf("Port = %f, want %f", cfg.Port, 8080.0)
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
	defer func() {
		if err := os.Remove(tmpfile.Name()); err != nil {
			t.Logf("Warning: failed to remove temp file: %v", err)
		}
	}()

	if _, err := tmpfile.WriteString(content); err != nil {
		t.Fatal(err)
	}
	if err := tmpfile.Close(); err != nil {
		t.Fatal(err)
	}

	var cfg struct {
		Host string  `tlps:"host"`
		Port float64 `tlps:"port"`
	}

	err = UnmarshalFile(tmpfile.Name(), &cfg)
	if err != nil {
		t.Fatalf("UnmarshalFile failed: %v", err)
	}

	if cfg.Host != "localhost" {
		t.Errorf("Host = %q, want localhost", cfg.Host)
	}
	if cfg.Port != 8080 {
		t.Errorf("Port = %f, want %f", cfg.Port, 8080.0)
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

func TestUnmarshalLargeFloat(t *testing.T) {
	input := []byte(`const big = 999999999999.999;`)

	var cfg struct {
		Big float64 `tlps:"big"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("large float failed: %v", err)
	}
	if cfg.Big != 999999999999.999 {
		t.Errorf("Big = %f, want %f", cfg.Big, 999999999999.999)
	}
}

func TestUnmarshalScientificNotation(t *testing.T) {
	input := []byte(`const large = 1e6;`)

	var cfg struct {
		Large float64 `tlps:"large"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("scientific notation failed: %v", err)
	}
	if cfg.Large != 1000000 {
		t.Errorf("Large = %f, want %f", cfg.Large, 1000000.0)
	}
}

func TestUnmarshalEmptyArrayIntoFixedArray(t *testing.T) {
	input := []byte(`const items = [];`)

	var cfg struct {
		Items [3]string `tlps:"items"`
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
		Items [3]float64 `tlps:"items"`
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
		Host string  `tlps:"host"`
		Port float64 `tlps:"port"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("return statement failed: %v", err)
	}
	if cfg.Host != "example.com" {
		t.Errorf("Host = %q, want %q", cfg.Host, "example.com")
	}
	if cfg.Port != 443 {
		t.Errorf("Port = %f, want %f", cfg.Port, 443.0)
	}
}

func TestUnmarshalReturnNonMap(t *testing.T) {
	input := []byte(`
		const x = 42;
		return x;
	`)

	var cfg struct {
		X float64 `tlps:"x"`
	}
	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Error("expected error when return target is not a map")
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
		Known string `tlps:"known"`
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
		Host string `tlps:"host"`
	}
	type Outer struct {
		Inner
		Port float64 `tlps:"port"`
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
		t.Errorf("Port = %f, want %f", cfg.Port, 8080.0)
	}
}

func TestUnmarshalNegativeNumber(t *testing.T) {
	input := []byte(`const temp = -10.5;`)

	var cfg struct {
		Temp float64 `tlps:"temp"`
	}
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("negative number failed: %v", err)
	}
	if cfg.Temp != -10.5 {
		t.Errorf("Temp = %f, want %f", cfg.Temp, -10.5)
	}
}

func TestErrorContextFormatting(t *testing.T) {
	tests := []struct {
		name        string
		input       string
		wantLine    string
		wantContext bool // Whether error should have source context
	}{
		{
			name:        "invalid syntax - has context",
			input:       "const port = @;",
			wantLine:    "1 | const port = @;",
			wantContext: true,
		},
		{
			name:        "missing value - has context",
			input:       "const host = ;",
			wantLine:    "1 | const host = ;",
			wantContext: true,
		},
		{
			name:        "type mismatch in const - no context (applied later)",
			input:       `const value = { port: "string" };`,
			wantLine:    "",
			wantContext: false, // Stored value errors don't have context
		},
		{
			name:        "type mismatch via return - no context (stored value)",
			input:       `const port = "string"; return port;`,
			wantLine:    "",
			wantContext: false, // Stored value errors don't have context
		},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			var cfg struct {
				Port  float64 `tlps:"port"`
				Value struct {
					Port float64 `tlps:"port"`
				} `tlps:"value"`
			}

			err := Unmarshal([]byte(tt.input), &cfg)
			if err == nil {
				t.Fatal("expected error, got nil")
			}

			errMsg := err.Error()

			if tt.wantContext {
				// Check that error contains the source line
				if !strings.Contains(errMsg, tt.wantLine) {
					t.Errorf("error should contain source line\nwant: %s\ngot: %s", tt.wantLine, errMsg)
				}

				// Check that error contains caret marker
				if !strings.Contains(errMsg, "^") {
					t.Errorf("error should contain caret marker, got: %s", errMsg)
				}

				// Check that error has proper position format (not 0:0)
				if strings.Contains(errMsg, "0:0") {
					t.Errorf("error should have valid position, got: %s", errMsg)
				}
			} else {
				// Stored value errors should NOT have context
				if strings.Contains(errMsg, "1 |") {
					t.Errorf("stored value error should not contain source context, got: %s", errMsg)
				}
				if strings.Contains(errMsg, "^") {
					t.Errorf("stored value error should not contain caret marker, got: %s", errMsg)
				}
			}
		})
	}
}

func TestUnmarshalUnexportedFieldAssignment(t *testing.T) {
	type Inner struct {
		Exported   float64
		unexported float64 // Note: lowercase, unexported
	}

	input := []byte(`const value = { exported: 42, unexported: 10 };`)

	var cfg struct {
		Value Inner `tlps:"value"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	// Exported field should be set
	if cfg.Value.Exported != 42 {
		t.Errorf("Exported field = %f, want 42", cfg.Value.Exported)
	}

	// Unexported field should not be set (remains zero value)
	if cfg.Value.unexported != 0 {
		t.Errorf("unexported field should remain 0, got %f", cfg.Value.unexported)
	}
}

func TestUnmarshalSetGoValueUnexportedField(t *testing.T) {
	// Test that setGoValue correctly handles CanSet() check after pointer unwrapping
	type Inner struct {
		Exported float64
	}

	input := []byte(`const value = { exported: 42 };`)

	var cfg struct {
		Value *Inner `tlps:"value"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	// The value should be set correctly
	if cfg.Value == nil {
		t.Fatal("Value should not be nil")
	}
	if cfg.Value.Exported != 42 {
		t.Errorf("Exported field = %f, want 42", cfg.Value.Exported)
	}
}

// --- Hyphenated Keys Tests ---

func TestUnmarshalHyphenatedKeys(t *testing.T) {
	// Hyphenated keys must be quoted strings (e.g., "lib-a") since
	// the hyphen character is treated as a minus operator in bare identifiers.
	// This is consistent with TulipScript syntax and mainstream language design.
	input := []byte(`
		const dependencies = {
			"lib-a": { version: "1.0.0" },
			"web-framework": { version: "2.0.0" },
			"my-lib": { version: "3.0.0" }
		};
	`)

	var cfg struct {
		Dependencies map[string]any `tlps:"dependencies"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal with hyphenated keys failed: %v", err)
	}

	if cfg.Dependencies == nil {
		t.Fatal("Dependencies should not be nil")
	}

	expectedKeys := []string{"lib-a", "web-framework", "my-lib"}
	for _, key := range expectedKeys {
		if _, ok := cfg.Dependencies[key]; !ok {
			t.Errorf("Expected key %q not found in dependencies", key)
		}
	}
}

func TestUnmarshalQuotedStringKeys(t *testing.T) {
	input := []byte(`
		const config = {
			"lib-a": { version: "1.0.0" },
			"web-framework": { version: "2.0.0" }
		};
	`)

	var cfg map[string]any
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal with quoted string keys failed: %v", err)
	}

	if cfg["config"] == nil {
		t.Fatal("config should not be nil")
	}

	configObj := cfg["config"].(map[string]any)
	expectedKeys := []string{"lib-a", "web-framework"}
	for _, key := range expectedKeys {
		if _, ok := configObj[key]; !ok {
			t.Errorf("Expected key %q not found in config", key)
		}
	}
}

func TestRoundTripHyphenatedKeys(t *testing.T) {
	// Test that we can marshal and unmarshal hyphenated keys
	original := map[string]any{
		"lib-a": map[string]any{
			"version": "1.0.0",
		},
		"web-framework": map[string]any{
			"version": "2.0.0",
		},
	}

	// Marshal
	data, err := Marshal(original)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	// Verify the marshaled output contains hyphenated const names
	output := string(data)
	if !strings.Contains(output, "const lib-a =") {
		t.Errorf("Expected 'const lib-a =' in output, got:\n%s", output)
	}
	if !strings.Contains(output, "const web-framework =") {
		t.Errorf("Expected 'const web-framework =' in output, got:\n%s", output)
	}

	// Unmarshal
	var decoded map[string]any
	err = Unmarshal(data, &decoded)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	// Verify the round trip
	if len(decoded) != len(original) {
		t.Errorf("Decoded map has %d keys, want %d", len(decoded), len(original))
	}

	for key := range original {
		if _, ok := decoded[key]; !ok {
			t.Errorf("Key %q missing after round trip", key)
		}
	}
}

func TestMarshalHyphenatedStructField(t *testing.T) {
	type Config struct {
		LibA          map[string]any `tlps:"lib-a"`
		WebFramework  map[string]any `tlps:"web-framework"`
	}

	cfg := Config{
		LibA: map[string]any{"version": "1.0.0"},
		WebFramework: map[string]any{"version": "2.0.0"},
	}

	output, err := Marshal(cfg)
	if err != nil {
		t.Fatalf("Marshal failed: %v", err)
	}

	outputStr := string(output)
	if !strings.Contains(outputStr, "const lib-a =") {
		t.Errorf("Expected 'const lib-a =' in output, got:\n%s", outputStr)
	}
	if !strings.Contains(outputStr, "const web-framework =") {
		t.Errorf("Expected 'const web-framework =' in output, got:\n%s", outputStr)
	}
}

func TestUnmarshalHyphenatedKeysIntoStruct(t *testing.T) {
	// Hyphenated keys must be quoted strings (e.g., "lib-a") since
	// the hyphen character is treated as a minus operator in bare identifiers.
	// This is consistent with TulipScript syntax and mainstream language design.
	input := []byte(`
		const config = {
			"lib-a": { version: "1.0.0" },
			"web-framework": { version: "2.0.0" }
		};
	`)

	type Dependency struct {
		Version string `tlps:"version"`
	}

	var cfg struct {
		Config map[string]Dependency `tlps:"config"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal into struct with hyphenated keys failed: %v", err)
	}

	if cfg.Config == nil {
		t.Fatal("Config should not be nil")
	}

	if cfg.Config["lib-a"].Version != "1.0.0" {
		t.Errorf("lib-a version = %q, want %q", cfg.Config["lib-a"].Version, "1.0.0")
	}
	if cfg.Config["web-framework"].Version != "2.0.0" {
		t.Errorf("web-framework version = %q, want %q", cfg.Config["web-framework"].Version, "2.0.0")
	}
}

func TestUnmarshalMixedKeyStyles(t *testing.T) {
	// Test that we can mix regular identifiers and quoted string keys
	// (hyphenated keys must be quoted strings)
	input := []byte(`
		const config = {
			regular: "value1",
			"lib-a": "value2",
			"web-framework": "value3"
		};
	`)

	var cfg map[string]any
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal with mixed key styles failed: %v", err)
	}

	configObj := cfg["config"].(map[string]any)
	if configObj["regular"] != "value1" {
		t.Errorf("regular = %v, want value1", configObj["regular"])
	}
	if configObj["lib-a"] != "value2" {
		t.Errorf("lib-a = %v, want value2", configObj["lib-a"])
	}
	if configObj["web-framework"] != "value3" {
		t.Errorf("web-framework = %v, want value3", configObj["web-framework"])
	}
}
