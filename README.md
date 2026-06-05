# 🌷 tlps

> **Declarative, schema-driven data format for TulipScript**

A type-safe, declarative data format that uses `.tlps` files with a simple, readable syntax based on TulipScript's `const` declarations. Designed as a drop-in replacement for `encoding/json` with enhanced features for schema validation, type safety, and structured data modeling. Schema validation with struct definitions is planned for the next release.

---

## ✨ Why tlps?

**tlps** combines declarative syntax with type safety, leveraging TulipScript's natural syntax to provide a readable, self-documenting data format. Unlike traditional data formats, tlps provides:

- 🎯 **Declarative Syntax**: Write data using TulipScript's `const` declarations—clean, readable, and self-documenting
- 🔒 **Type Safety**: Compile-time guarantees with automatic struct mapping
- 💬 **Documentation-First**: Comments support means your schema documents itself
- 🌍 **Unicode-Native**: Full international character support out of the box
- ⚡ **Developer Experience**: Familiar Go API that drops in wherever you use `encoding/json`

---

## 📦 Installation

```bash
go get github.com/nathansandev/tlps
```

---

## 📄 File Extension

**`.tlps`** = **Tulip** **P**aradigm **Schema**

| Extension | Purpose |
|-----------|---------|
| `.tlp` | Executable TulipScript code |
| `.tlps` | Declarative, schema-driven TulipScript data |

---

## 🎯 Quick Start

### Basic Usage

```go
package main

import (
    "fmt"
    "github.com/nathansandev/tlps"
)

func main() {
    // Define your config struct
    var config struct {
        Host     string   `tlps:"host"`
        Port     int      `tlps:"port"`
        Debug    bool     `tlps:"debug"`
        Features []string `tlps:"features"`
    }

    // Parse tlps data
    data := `
        const host = "localhost";
        const port = 8080;
        const debug = true;
        const features = ["auth", "logging"];
    `

    err := tlps.Unmarshal([]byte(data), &config)
    if err != nil {
        panic(err)
    }

    fmt.Printf("Host: %s\n", config.Host)
    fmt.Printf("Port: %d\n", config.Port)
}
```

### File Parsing

```go
var config struct {
    Name    string   `tlps:"name"`
    Version string   `tlps:"version"`
    Modules []string `tlps:"modules"`
}

// Parse from .tlps file
err := tlps.UnmarshalFile("project.tlps", &config)
if err != nil {
    panic(err)
}
```

### Marshaling

```go
config := struct {
    Host string `tlps:"host"`
    Port int    `tlps:"port"`
}{
    Host: "localhost",
    Port: 8080,
}

data, err := tlps.Marshal(&config)
if err != nil {
    panic(err)
}

fmt.Println(string(data))
// Output:
// const host = "localhost";
// const port = 8080;
```

---

## 📖 Supported Syntax

tlps uses declarative data declarations:

```tlps
// Primitives
const host = "localhost";
const port = 8080;
const enabled = true;

// Arrays
const features = ["auth", "logging", "metrics"];

// Maps
const server = {
    host: "localhost",
    port: 8080,
    tls: true
};

// Nested maps
const config = {
    server: {
        host: "localhost",
        port: 8080
    },
    database: {
        host: "db.example.com",
        port: 5432
    }
};

// Keys with special characters must be quoted strings
const dependencies = {
    "lib-a": { version: "1.0.0" },
    "web-framework": { version: "2.0.0" }
};
```

> **Note:** Hyphenated keys and keys with special characters must be quoted strings. Bare identifiers cannot contain hyphens since `-` is treated as the minus operator, consistent with TulipScript syntax and mainstream language design.

---

## 🏷️ Struct Tags

Use the `tlps` struct tag to map fields to schema names:

```go
var config struct {
    Host     string `tlps:"host"`        // Maps to "host" const
    Port     int    `tlps:"port"`        // Maps to "port" const
    UserName string `tlps:"username"`    // Maps to "username" const
}
```

**Field name mapping priority:**
1. `tlps` tag → exact match
2. PascalCase field names → kebab-case (e.g., `HostName` → "host-name")
3. Exact field name → lowercased version

---

## 📚 API Reference

### `Unmarshal(data []byte, v any) error`
Parses tlps data and stores the result in `v`. `v` must be a non-nil pointer to a struct or map.

### `UnmarshalFile(path string, v any) error`
Reads and parses a `.tlps` file.

### `Marshal(v any) ([]byte, error)`
Returns the tlps encoding of `v`.

### `NewDecoder(r io.Reader) *Decoder`
Creates a decoder that reads from an input stream.

### `NewEncoder(w io.Writer) *Encoder`
Creates an encoder that writes to an output stream.

---

## 📊 Comparison

| Feature | tlps | JSON | YAML | TOML |
|---------|------|------|------|------|
| Comments | ✅ Yes | ❌ No | ✅ Yes | ✅ Yes |
| Trailing commas | ✅ Yes | ❌ No | N/A | N/A |
| TulipScript syntax | ✅ Yes | ❌ No | ❌ No | ❌ No |
| Schema validation | 🔜 Planned* | ❌ No | ❌ No | ❌ No |
| Unambiguous types | ✅ Yes | ⚠️ Number/float | ⚠️ Number/float | ✅ Yes |
| Clear error messages | ✅ Yes | ⚠️ No | ⚠️ No | ✅ Yes |
| Go struct tags | ✅ Yes | ✅ Yes | ⚠️ Limited | ✅ Yes |
| Unicode identifiers | ✅ Yes | ⚠️ Limited | ⚠️ Limited | ⚠️ Limited |

> *Schema validation with struct definitions is planned for the next minor release (v0.2.1).

---

## 🔗 Project Links

- **[TulipScript](https://github.com/nathansandev/tulipscript)** - Main language repository
- **[Garden](https://github.com/nathansandev/tulipscript/tree/main/cmd/garden)** - Package manager powered by tlps
