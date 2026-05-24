# 🌷 tlpconfig

**TulipScript Config Format**

Declarative configuration for TulipScript projects. Uses `.tlpc` files with a simple, readable syntax based on TulipScript's `const` declarations.

## Features

- **TulipScript syntax**: Native configuration format using `const` declarations
- **Type-safe**: Automatic mapping to Go structs with struct tags
- **Standard library API**: Drop-in replacement for `encoding/json`
- **Comments supported**: Inline documentation in config files
- **Clear error messages**: Detailed position information for syntax errors
- **Unicode support**: Full identifier support for international characters

## Installation

```bash
go get github.com/nathansandev/tlpconfig
```

## File Extension

**`.tlpc`** = **T**ulip**s**cript **C**on**f**ig

- `.tlp`  - Executable TulipScript code
- `.tlpc` - Declarative TulipScript configuration

## Quick Start

### Basic Usage

```go
package main

import (
    "fmt"
    "github.com/nathansandev/tlpconfig"
)

func main() {
    // Define your config struct
    var config struct {
        Host     string   `tlpc:"host"`
        Port     int      `tlpc:"port"`
        Debug    bool     `tlpc:"debug"`
        Features []string `tlpc:"features"`
    }

    // Parse tlpconfig data
    data := `
        const host = "localhost";
        const port = 8080;
        const debug = true;
        const features = ["auth", "logging"];
    `

    err := tlpconfig.Unmarshal([]byte(data), &config)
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
    Name    string   `tlpc:"name"`
    Version string   `tlpc:"version"`
    Modules []string `tlpc:"modules"`
}

// Parse from .tlpc file
err := tlpconfig.UnmarshalFile("project.tlpc", &config)
if err != nil {
    panic(err)
}
```

### Marshaling

```go
config := struct {
    Host string `tlpc:"host"`
    Port int    `tlpc:"port"`
}{
    Host: "localhost",
    Port: 8080,
}

data, err := tlpconfig.Marshal(&config)
if err != nil {
    panic(err)
}

fmt.Println(string(data))
// Output:
// const host = "localhost";
// const port = 8080;
```

## Supported Syntax

tlpconfig only accepts data declarations:

```tlpc
// Primitives
const host = "localhost";
const port = 8080;
const enabled = true;

// Arrays
const features = ["auth", "logging", "metrics"];

// Objects
const server = {
    host: "localhost",
    port: 8080,
    tls: true
};

// Nested structures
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
```

## Struct Tags

Use the `tlpc` struct tag to map fields to configuration names:

```go
var config struct {
    Host     string `tlpc:"host"`        // Maps to "host" const
    Port     int    `tlpc:"port"`        // Maps to "port" const
    UserName string `tlpc:"username"`    // Maps to "username" const
}
```

Field names are automatically converted from:
- `tlpc` tag → exact match
- PascalCase field names → kebab-case (e.g., `HostName` → "host-name")
- Exact field name → lowercased version

## API Reference

### `Unmarshal(data []byte, v any) error`
Parses tlpconfig data and stores the result in `v`. `v` must be a non-nil pointer to a struct or map.

### `UnmarshalFile(path string, v any) error`
Reads and parses a `.tlpc` file.

### `Marshal(v any) ([]byte, error)`
Returns the tlpconfig encoding of `v`.

### `NewDecoder(r io.Reader) *Decoder`
Creates a decoder that reads from an input stream.

### `NewEncoder(w io.Writer) *Encoder`
Creates an encoder that writes to an output stream.

## Comparison

| Feature | tlpconfig | JSON | YAML | TOML |
|---------|-----------|------|------|------|
| Comments | ✅ Yes | ❌ No | ✅ Yes | ✅ Yes |
| Trailing commas | ✅ Yes | ❌ No | N/A | N/A |
| TulipScript syntax | ✅ Yes | ❌ No | ❌ No | ❌ No |
| Unambiguous types | ✅ Yes | ⚠️ Number/float | ⚠️ Number/float | ✅ Yes |
| Clear error messages | ✅ Yes | ⚠️ No | ⚠️ No | ✅ Yes |

## When to Use tlpconfig

- **TulipScript projects**: Native configuration format
- **Go applications**: Simple config parsing with a familiar API
- **Projects requiring comments**: Unlike JSON, tlpconfig supports inline documentation
- **Config-heavy applications**: Clear, maintainable configuration files
- **Type-safe configurations**: Compile-time safety with struct tags

## Project Links

- [TulipScript](https://github.com/nathansandev/tulipscript) - Main language
- [Garden](https://github.com/nathansandev/tulipscript/tree/main/cmd/garden) - Package manager that uses tlpconfig

## License

MIT
