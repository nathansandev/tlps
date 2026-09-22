package tlps

import (
	"errors"
	"strings"
	"testing"
)

type structDefWeapon struct {
	Name   string  `tlps:"name"`
	Damage float64 `tlps:"damage"`
	Rarity string  `tlps:"rarity"`
}

type structDefPoint struct {
	X float64 `tlps:"x"`
	Y float64 `tlps:"y"`
}

type structDefStats struct {
	Health float64 `tlps:"health"`
	Mana   float64 `tlps:"mana"`
}

type structDefPlayer struct {
	Name  string         `tlps:"name"`
	Stats structDefStats `tlps:"stats"`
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
		Required string   `tlps:"required"`
	}

	var cfg Config
	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Name != nil {
		t.Errorf("Name should be nil, got %v", cfg.Name)
	}
	if cfg.Enabled != nil {
		t.Errorf("Enabled should be nil, got %v", cfg.Enabled)
	}

	if cfg.Port == nil {
		t.Errorf("Port should not be nil")
	} else if *cfg.Port != 8080 {
		t.Errorf("Port = %f, want %f", *cfg.Port, 8080.0)
	}

	if cfg.Required != "" {
		t.Errorf("Required should be empty string, got %q", cfg.Required)
	}
}

func TestUnmarshalExactInteger(t *testing.T) {
	input := []byte(`const port = 8080;`)

	var cfg struct {
		Port int `tlps:"port"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("exact integer decode failed: %v", err)
	}
	if cfg.Port != 8080 {
		t.Errorf("Port = %d, want 8080", cfg.Port)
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
		Temp   float64 `tlps:"temp"`
		Offset float64 `tlps:"offset"`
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
		if err := Unmarshal(input, &cfg); err == nil {
			t.Fatal("untyped empty arrays require contextual type syntax")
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

func TestUnmarshalMapTrailingComma(t *testing.T) {
	input := []byte(`
		const server = {
			host: "localhost",
			port: 8080,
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

func TestUnmarshalMapNestedTrailingComma(t *testing.T) {
	input := []byte(`
		const dependencies = {
			sdl2: {
				source: "github.com/libsdl-org/SDL",
				version: "2.28.0",
			},
		};
	`)

	type DepSpec struct {
		Source  string `tlps:"source"`
		Version string `tlps:"version"`
	}

	var cfg struct {
		Dependencies map[string]DepSpec `tlps:"dependencies"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if cfg.Dependencies == nil {
		t.Fatal("Dependencies should not be nil")
	}
	spec, ok := cfg.Dependencies["sdl2"]
	if !ok {
		t.Fatal("Dependencies should contain 'sdl2'")
	}
	if spec.Source != "github.com/libsdl-org/SDL" {
		t.Errorf("sdl2.Source = %q, want %q", spec.Source, "github.com/libsdl-org/SDL")
	}
	if spec.Version != "2.28.0" {
		t.Errorf("sdl2.Version = %q, want %q", spec.Version, "2.28.0")
	}
}

func TestUnmarshalMapTrailingCommaAfterNested(t *testing.T) {
	input := []byte(`
		const dependencies = {
			sdl2: {
				source: "github.com/libsdl-org/SDL",
				version: "2.28.0",
			},
			imgui: {
				source: "github.com/ocornut/imgui",
				version: "1.90.0",
			},
		};
	`)

	type DepSpec struct {
		Source  string `tlps:"source"`
		Version string `tlps:"version"`
	}

	var cfg struct {
		Dependencies map[string]DepSpec `tlps:"dependencies"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if len(cfg.Dependencies) != 2 {
		t.Fatalf("Dependencies should have 2 entries, got %d", len(cfg.Dependencies))
	}

	if cfg.Dependencies["sdl2"].Version != "2.28.0" {
		t.Errorf("sdl2.Version = %q, want %q", cfg.Dependencies["sdl2"].Version, "2.28.0")
	}
	if cfg.Dependencies["imgui"].Version != "1.90.0" {
		t.Errorf("imgui.Version = %q, want %q", cfg.Dependencies["imgui"].Version, "1.90.0")
	}
}

func TestUnmarshalArrayTrailingComma(t *testing.T) {
	input := []byte(`
		const items = [
			"apple",
			"banana",
			"cherry",
		];
	`)

	var cfg struct {
		Items []string `tlps:"items"`
	}

	err := Unmarshal(input, &cfg)
	if err != nil {
		t.Fatalf("Unmarshal failed: %v", err)
	}

	if len(cfg.Items) != 3 {
		t.Fatalf("Items should have 3 elements, got %d", len(cfg.Items))
	}
	if cfg.Items[0] != "apple" || cfg.Items[1] != "banana" || cfg.Items[2] != "cherry" {
		t.Errorf("Items = %v, want [apple banana cherry]", cfg.Items)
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
	if port, ok := cfg["port"].(Number); !ok || port.String() != "8080" {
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

func TestReturnIsNotTLPS(t *testing.T) {
	input := []byte(`
		const x = 42;
		return x;
	`)

	var cfg struct {
		X float64 `tlps:"x"`
	}
	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Error("expected return to be rejected")
	}
}

func TestUnmarshalUnknownConstRejected(t *testing.T) {
	input := []byte(`
		const known = "value";
		const unknown_field = 99;
	`)

	var cfg struct {
		Known string `tlps:"known"`
	}
	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Fatal("unknown const should be rejected")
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

func TestUnmarshalUnexportedFieldAssignment(t *testing.T) {
	type Inner struct {
		Exported   float64
		unexported float64
	}
	_ = Inner{}.unexported

	input := []byte(`const value = { exported: 42, unexported: 10 };`)

	var cfg struct {
		Value Inner `tlps:"value"`
	}

	err := Unmarshal(input, &cfg)
	if err == nil {
		t.Fatal("unknown unexported field should be rejected")
	}
}

func TestUnmarshalSetGoValueUnexportedField(t *testing.T) {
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

	if cfg.Value == nil {
		t.Fatal("Value should not be nil")
	}
	if cfg.Value.Exported != 42 {
		t.Errorf("Exported field = %f, want 42", cfg.Value.Exported)
	}
}

func TestUnmarshalHyphenatedKeys(t *testing.T) {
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

func TestUnmarshalHyphenatedKeysIntoStruct(t *testing.T) {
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

func TestUnmarshalRejectsUnquotedReservedObjectKey(t *testing.T) {
	var root map[string]any
	if err := Unmarshal([]byte(`const value = { default: 1 };`), &root); err == nil {
		t.Fatal("unquoted reserved object key should be rejected")
	}
}

func TestUnmarshalStructInstantiation(t *testing.T) {
	type pointCfg struct {
		P structDefPoint `tlps:"p"`
	}

	t.Run("empty instantiation uses all defaults", func(t *testing.T) {
		input := `
			struct Point { x = 0; y = 0 }
			const p = Point{}
		`
		var cfg pointCfg
		assertUnmarshalOK(t, input, &cfg)
		if cfg.P.X != 0 || cfg.P.Y != 0 {
			t.Errorf("defaults not applied: got X=%v, Y=%v, want 0, 0", cfg.P.X, cfg.P.Y)
		}
	})

	t.Run("full override", func(t *testing.T) {
		input := `
			struct Point { x = 0; y = 0 }
			const p = Point{x = 10, y = 20}
		`
		var cfg pointCfg
		assertUnmarshalOK(t, input, &cfg)
		if cfg.P.X != 10 || cfg.P.Y != 20 {
			t.Errorf("overrides not applied: got X=%v, Y=%v, want 10, 20", cfg.P.X, cfg.P.Y)
		}
	})

	t.Run("partial override keeps missing defaults", func(t *testing.T) {
		input := `
			struct Point { x = 0; y = 0 }
			const p = Point{x = 10}
		`
		var cfg pointCfg
		assertUnmarshalOK(t, input, &cfg)
		if cfg.P.X != 10 {
			t.Errorf("x not set: got X=%v, want 10", cfg.P.X)
		}
		if cfg.P.Y != 0 {
			t.Errorf("y should be default: got Y=%v, want 0", cfg.P.Y)
		}
	})

	t.Run("struct with string and number defaults", func(t *testing.T) {
		input := `
			struct Weapon { name = ""; damage = 0; rarity = "common" }
			const w = Weapon{name = "Excalibur", damage = 99.5}
		`
		var cfg struct {
			W structDefWeapon `tlps:"w"`
		}
		assertUnmarshalOK(t, input, &cfg)
		if cfg.W.Name != "Excalibur" {
			t.Errorf("Name = %q, want %q", cfg.W.Name, "Excalibur")
		}
		if cfg.W.Damage != 99.5 {
			t.Errorf("Damage = %v, want 99.5", cfg.W.Damage)
		}
		if cfg.W.Rarity != "common" {
			t.Errorf("Rarity = %q, want %q (default)", cfg.W.Rarity, "common")
		}
	})

	t.Run("error unknown field", func(t *testing.T) {
		input := `
			struct Point { x = 0; y = 0 }
			const p = Point{z = 5}
		`
		var cfg pointCfg
		_ = assertUnmarshalError(t, input, &cfg, ErrUnknownField)
	})

	t.Run("error unknown struct type", func(t *testing.T) {
		input := `const p = UnknownType{x = 1}`
		var cfg pointCfg
		_ = assertUnmarshalError(t, input, &cfg, ErrUnknownStruct)
	})

	t.Run("nested struct instantiation", func(t *testing.T) {
		input := `
			struct Stats { health = 100; mana = 50 }
			struct Player { name = "Hero"; stats = Stats{} }
			const p = Player{name = "Conan", stats = Stats{health = 200, mana = 80}}
		`
		var cfg struct {
			P structDefPlayer `tlps:"p"`
		}
		assertUnmarshalOK(t, input, &cfg)
		if cfg.P.Name != "Conan" {
			t.Errorf("Name = %q, want 'Conan'", cfg.P.Name)
		}
		if cfg.P.Stats.Health != 200 {
			t.Errorf("Stats.Health = %v, want 200", cfg.P.Stats.Health)
		}
		if cfg.P.Stats.Mana != 80 {
			t.Errorf("Stats.Mana = %v, want 80", cfg.P.Stats.Mana)
		}
	})

	t.Run("struct instantiation in array", func(t *testing.T) {
		input := `
			struct Point { x = 0; y = 0 }
			const points = [Point{x = 1, y = 2}, Point{x = 3, y = 4}]
		`
		var cfg struct {
			Points []structDefPoint `tlps:"points"`
		}
		assertUnmarshalOK(t, input, &cfg)
		if len(cfg.Points) != 2 {
			t.Fatalf("expected 2 points, got %d", len(cfg.Points))
		}
		if cfg.Points[0].X != 1 || cfg.Points[0].Y != 2 {
			t.Errorf("Points[0] = %+v, want {1, 2}", cfg.Points[0])
		}
		if cfg.Points[1].X != 3 || cfg.Points[1].Y != 4 {
			t.Errorf("Points[1] = %+v, want {3, 4}", cfg.Points[1])
		}
	})

	t.Run("struct instantiation as object value", func(t *testing.T) {
		input := `
			struct Point { x = 0; y = 0 }
			const c = { pos: Point{x = 10, y = 20} }
		`
		var cfg struct {
			C struct {
				Pos structDefPoint `tlps:"pos"`
			} `tlps:"c"`
		}
		assertUnmarshalOK(t, input, &cfg)
		if cfg.C.Pos.X != 10 || cfg.C.Pos.Y != 20 {
			t.Errorf("Pos = %+v, want {10, 20}", cfg.C.Pos)
		}
	})

	t.Run("struct instantiation with extra whitespace", func(t *testing.T) {
		input := `
			struct Point { x = 0; y = 0 }
			const p = Point   {   x = 5  ,   y = 7   }
		`
		var cfg pointCfg
		assertUnmarshalOK(t, input, &cfg)
		if cfg.P.X != 5 || cfg.P.Y != 7 {
			t.Errorf("Point = %+v, want {5, 7}", cfg.P)
		}
	})

	t.Run("trailing comma in instantiation", func(t *testing.T) {
		input := `
			struct Point { x = 0; y = 0 }
			const p = Point{x = 1, y = 2,}
		`
		var cfg pointCfg
		assertUnmarshalOK(t, input, &cfg)
		if cfg.P.X != 1 || cfg.P.Y != 2 {
			t.Errorf("Point = %+v, want {1, 2}", cfg.P)
		}
	})
}

func TestUnmarshalCurrentLanguageForms(t *testing.T) {
	t.Run("file with only consts and no structs", func(t *testing.T) {
		input := `
			const host = "example.com";
			const port = 443;
			const tls = true;
		`
		var cfg struct {
			Host string  `tlps:"host"`
			Port float64 `tlps:"port"`
			TLS  bool    `tlps:"tls"`
		}
		assertUnmarshalOK(t, input, &cfg)
		if cfg.Host != "example.com" || cfg.Port != 443 || !cfg.TLS {
			t.Errorf("config = %+v", cfg)
		}
	})

	t.Run("mixed structs and anonymous maps", func(t *testing.T) {
		input := `
			struct Weapon { name = ""; damage = 0 }
			const w1 = Weapon{name = "Sword", damage = 10};
			const w2 = { name: "Axe", damage: 5 };
		`
		type Weapon struct {
			Name   string  `tlps:"name"`
			Damage float64 `tlps:"damage"`
		}
		var cfg struct {
			W1 Weapon `tlps:"w1"`
			W2 Weapon `tlps:"w2"`
		}
		assertUnmarshalOK(t, input, &cfg)
		if cfg.W1.Name != "Sword" || cfg.W1.Damage != 10 {
			t.Errorf("W1 = %+v, want {Sword, 10}", cfg.W1)
		}
		if cfg.W2.Name != "Axe" || cfg.W2.Damage != 5 {
			t.Errorf("W2 = %+v, want {Axe, 5}", cfg.W2)
		}
	})

	t.Run("struct before const", func(t *testing.T) {
		input := `
			struct Weapon { name = ""; damage = 0 }
			const w = Weapon{name = "Sword", damage = 10}
		`
		type Weapon struct {
			Name   string  `tlps:"name"`
			Damage float64 `tlps:"damage"`
		}
		var cfg struct {
			W Weapon `tlps:"w"`
		}
		assertUnmarshalOK(t, input, &cfg)
		if cfg.W.Name != "Sword" {
			t.Errorf("Name = %q, want 'Sword'", cfg.W.Name)
		}
	})

	t.Run("const before struct is rejected (single-pass)", func(t *testing.T) {
		input := `
			const w = Weapon{name = "Sword", damage = 10}
			struct Weapon { name = ""; damage = 0 }
		`
		type Weapon struct {
			Name   string  `tlps:"name"`
			Damage float64 `tlps:"damage"`
		}
		var cfg struct {
			W Weapon `tlps:"w"`
		}
		_ = assertUnmarshalError(t, input, &cfg, ErrUnknownStruct)
	})

	t.Run("error: const name conflicts with struct", func(t *testing.T) {
		input := `
			struct Weapon { name = "" }
			const Weapon = 1;
		`
		var cfg struct{}
		_ = assertUnmarshalError(t, input, &cfg, ErrStructConstConflict)
	})

	t.Run("error: struct name conflicts with const", func(t *testing.T) {
		input := `
			const Weapon = 1;
			struct Weapon { name = "" }
		`
		var cfg struct{}
		_ = assertUnmarshalError(t, input, &cfg, ErrStructConstConflict)
	})

	t.Run("struct-instantiation is rejected when no struct def exists", func(t *testing.T) {
		input := `const x = Foo{};`
		var cfg struct{}
		_ = assertUnmarshalError(t, input, &cfg, ErrUnknownStruct)
	})
}

func TestNamedDecodeRetainsNestedPositions(t *testing.T) {
	doc, err := Parse([]byte("const config = {\n  nested: {\n    bad: \"wrong\"\n  }\n};"))
	if err != nil {
		t.Fatal(err)
	}
	var target struct {
		Nested struct {
			Value float64 `tlps:"value"`
		} `tlps:"nested"`
	}
	err = doc.DecodeNamed("config", &target)
	if err == nil || !errors.Is(err, ErrUnknownField) {
		t.Fatalf("DecodeNamed error = %v, want unknown field", err)
	}
	if !strings.Contains(err.Error(), "3:5") || !strings.Contains(err.Error(), "bad") {
		t.Fatalf("nested diagnostic lost key position: %v", err)
	}
}

func TestDecodeDiagnosticRetainsValueSpanAndEscapedPath(t *testing.T) {
	doc, err := Parse([]byte(`const config = {"a/b~c": 256};`))
	if err != nil {
		t.Fatal(err)
	}
	var target struct {
		Value uint8 `tlps:"value"`
	}
	err = doc.DecodeNamed("config", &target)
	if err == nil {
		t.Fatal("expected unknown-field conversion error")
	}
	diagnostic, ok := DiagnosticOf(err)
	if !ok {
		t.Fatalf("missing diagnostic: %v", err)
	}
	if diagnostic.Code != CodeInvalidObjectKey || diagnostic.Phase != PhaseConversion || diagnostic.Path != "/values/config/a~1b~0c" {
		t.Fatalf("diagnostic metadata = %#v", diagnostic)
	}
	keyStart := strings.Index(doc.source, `"a/b~c"`)
	if diagnostic.PrimarySpan.Start.Offset != keyStart || diagnostic.PrimarySpan.End.Offset != keyStart+len(`"a/b~c"`) {
		t.Fatalf("diagnostic span = %#v, want quoted key span", diagnostic.PrimarySpan)
	}
}

func TestDecodeNumericDiagnosticRetainsLexemeSpan(t *testing.T) {
	doc, err := Parse([]byte(`const config = {value: 256};`))
	if err != nil {
		t.Fatal(err)
	}
	var target struct {
		Value uint8 `tlps:"value"`
	}
	err = doc.DecodeNamed("config", &target)
	if err == nil || !errors.Is(err, ErrNumericRange) {
		t.Fatalf("DecodeNamed error = %v, want numeric range", err)
	}
	diagnostic, ok := DiagnosticOf(err)
	if !ok || diagnostic.Code != CodeNumericRange || diagnostic.Phase != PhaseConversion {
		t.Fatalf("diagnostic metadata = %#v", diagnostic)
	}
	start := strings.Index(doc.source, "256")
	if diagnostic.PrimarySpan.Start.Offset != start || diagnostic.PrimarySpan.End.Offset != start+3 {
		t.Fatalf("numeric diagnostic span = %#v, want %d:%d", diagnostic.PrimarySpan, start, start+3)
	}
}

func TestDefaultDecodeRetainsNestedTypePosition(t *testing.T) {
	doc, err := Parse([]byte("const config = {\n  nested: {\n    value: \"wrong\"\n  }\n};\ndefault config;"))
	if err != nil {
		t.Fatal(err)
	}
	var target struct {
		Nested struct {
			Value float64 `tlps:"value"`
		} `tlps:"nested"`
	}
	err = doc.DecodeDefault(&target)
	if err == nil || !strings.Contains(err.Error(), "3:12") || !strings.Contains(err.Error(), "float64") {
		t.Fatalf("DecodeDefault error = %v, want value position and type", err)
	}
}

func TestNestedDestinationMapKeyTypeReturnsDecodeError(t *testing.T) {
	doc, err := Parse([]byte("const config = { nested: { value: 1 } };"))
	if err != nil {
		t.Fatal(err)
	}
	var target struct {
		Nested map[int]any `tlps:"nested"`
	}
	err = doc.DecodeNamed("config", &target)
	if err == nil || !strings.Contains(err.Error(), "map key type must be string") {
		t.Fatalf("DecodeNamed error = %v, want positional map-key error", err)
	}
	if !strings.HasPrefix(err.Error(), "tlps: 1:") {
		t.Fatalf("DecodeNamed error = %v, want source position", err)
	}
}

func TestDecodeErrorsPreserveEveryMatchingCause(t *testing.T) {
	first := decodeError{msg: "first", code: CodeTypeMismatch, phase: PhaseConversion, cause: ErrTypeMismatch}
	second := decodeError{msg: "second", code: CodeNumericRange, phase: PhaseConversion, cause: ErrNumericRange}
	aggregated := decodeErrors{first, second}
	if !errors.Is(aggregated, ErrTypeMismatch) || !errors.Is(aggregated, ErrNumericRange) {
		t.Fatal("aggregated diagnostics did not expose every matching cause")
	}
	diagnostics := aggregated.Diagnostics()
	if len(diagnostics) != 2 || diagnostics[0].Code != CodeTypeMismatch || diagnostics[1].Code != CodeNumericRange {
		t.Fatalf("aggregated diagnostics = %#v", diagnostics)
	}
}

func TestUnmarshalEmptyArrayIntoFixedArray(t *testing.T) {
	input := []byte(`const items = [];`)

	var cfg struct {
		Items [3]string `tlps:"items"`
	}
	if err := Unmarshal(input, &cfg); err == nil {
		t.Fatal("untyped empty arrays require contextual type syntax")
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

func TestAnonymousFieldsAreStructural(t *testing.T) {
	type Base struct {
		Host string `tlps:"host"`
	}
	type Config struct {
		Base
		Port int `tlps:"port"`
	}

	var got struct {
		Config Config `tlps:"config"`
	}
	if err := Unmarshal([]byte(`const config = { base: { host: "localhost" }, port: 8080 };`), &got); err != nil {
		t.Fatalf("nested anonymous field decode failed: %v", err)
	}
	if got.Config.Host != "localhost" || got.Config.Port != 8080 {
		t.Fatalf("decoded config = %#v", got.Config)
	}

	var flattened struct {
		Config Config `tlps:"config"`
	}
	if err := Unmarshal([]byte(`const config = { host: "localhost", port: 8080 };`), &flattened); err == nil {
		t.Fatal("flattened anonymous field input should be rejected")
	}
}

func TestAnonymousFieldTagsAndPointersAreStructural(t *testing.T) {
	type Base struct {
		Host string `tlps:"host"`
	}
	type Config struct {
		*Base `tlps:"baseConfig"`
		Port  int `tlps:"port"`
	}

	var got struct {
		Config Config `tlps:"config"`
	}
	if err := Unmarshal([]byte(`const config = { baseConfig: { host: "localhost" }, port: 8080 };`), &got); err != nil {
		t.Fatalf("tagged anonymous pointer decode failed: %v", err)
	}
	if got.Config.Base == nil || got.Config.Base.Host != "localhost" || got.Config.Port != 8080 {
		t.Fatalf("decoded tagged config = %#v", got.Config)
	}
}

// TestDecoder covers the stream-oriented public decoder API.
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

// Test helpers.
//
// assertUnmarshalOK runs Unmarshal and fails the test on any error. It is
// used when the relevant assertion concerns the resulting Go value.
func assertUnmarshalOK(t *testing.T, input string, v any) {
	t.Helper()
	if err := Unmarshal([]byte(input), v); err != nil {
		t.Fatalf("Unmarshal(%q) returned unexpected error: %v", trim(input), err)
	}
}

// assertUnmarshalError runs Unmarshal and fails the test if it succeeds.
// When cause is non-nil, the test also fails if the returned error
// doesn't match (via errors.Is).
func assertUnmarshalError(t *testing.T, input string, v any, cause error) error {
	t.Helper()
	err := Unmarshal([]byte(input), v)
	if err == nil {
		t.Fatalf("Unmarshal(%q) returned nil error, want one (cause=%v)", trim(input), cause)
	}
	if cause != nil && !errors.Is(err, cause) {
		t.Fatalf("Unmarshal(%q) error = %v, want errors.Is(_, %v) == true", trim(input), err, cause)
	}
	return err
}

// assertPositionalError asserts that an error from Unmarshal includes the
// standard "tlps:" prefix with a line:column position.
func assertPositionalError(t *testing.T, err error, mustContain ...string) {
	t.Helper()
	if err == nil {
		t.Fatal("expected positional error, got nil")
	}
	msg := err.Error()
	if !strings.HasPrefix(msg, "tlps:") {
		t.Errorf("error should start with 'tlps:', got: %s", msg)
	}
	if strings.Count(msg, ":") < 2 {
		t.Errorf("error should include line:col, got: %s", msg)
	}
	for _, sub := range mustContain {
		if !strings.Contains(msg, sub) {
			t.Errorf("error should contain %q, got: %s", sub, msg)
		}
	}
}

func trim(s string) string {
	if i := strings.IndexByte(s, '\n'); i >= 0 {
		return strings.TrimSpace(s[:i]) + "..."
	}
	return strings.TrimSpace(s)
}
