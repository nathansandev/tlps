# 🌷 tlps

> **Declarative, schema-driven data format for TulipScript**

A type-safe, declarative data format that uses `.tlps` files with a simple, readable syntax based on TulipScript's `const` declarations. Designed as a drop-in replacement for `encoding/json` with enhanced features for schema validation, type safety, and structured data modeling.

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

tlps uses declarative data declarations with optional struct definitions for schema validation:

```tlps
// Struct definitions (optional, for schema validation)
struct Weapon {
    name = "";
    damage = 0;
    rarity = "common"
}

// Primitives
const host = "localhost";
const port = 8080;
const enabled = true;

// Arrays
const features = ["auth", "logging", "metrics"];

// Anonymous maps
const server = {
    host: "localhost",
    port: 8080,
    tls: true
};

// Nested anonymous maps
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

// Struct instantiation (validated against the struct schema)
const defaultWeapon = Weapon{};
const excalibur = Weapon{name = "Excalibur", damage = 99.5};

// Nested struct instantiation
struct Stats {
    health = 100;
    mana = 50
}
struct Player {
    name = "Hero";
    stats = Stats{}
}
const warrior = Player{name = "Conan", stats = Stats{health = 150, mana = 80}};

// Anonymous maps still work alongside named structs
const enemyWeapon = { name: "Rusty Sword", damage: 5 };
```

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

## 🧱 Struct Definitions (Schema Validation)

Define reusable schemas with the `struct` keyword. Struct fields use `=`
for assignment and `;` as the separator. Default values are merged into
every instantiation, so any field you don't override keeps its default.

```tlps
struct Weapon {
    name = "";
    damage = 0;
    rarity = "common"
}

const excalibur = Weapon{name = "Excalibur", damage = 99.5};
// Result: { name: "Excalibur", damage: 99.5, rarity: "common" }

const defaultSword = Weapon{};
// Result: { name: "", damage: 0, rarity: "common" }
```

**Validation rules:**

- Unknown fields in an instantiation produce an error.
- Unknown struct names in an instantiation produce an error.
- Duplicate struct definitions produce an error.
- Struct names cannot collide with const names (in either order).
- Structs must be defined before they are instantiated. The decoder is
  single-pass: a struct definition must appear before the first `const`
  that references it.

**Error examples:**

```text
tlps: 3:20: field 'unknownField' not defined in struct 'Weapon'

   3 | const w = Weapon{unknownField = 1}
                       ^
```

```text
tlps: 2:1: duplicate struct definition: 'Weapon'

   2 | struct Weapon { damage = 0 }
         ^
```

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
| Schema validation | ✅ Yes (structs) | ❌ No | ❌ No | ❌ No |
| Unambiguous types | ✅ Yes | ⚠️ Number/float | ⚠️ Number/float | ✅ Yes |
| Clear error messages | ✅ Yes | ⚠️ No | ⚠️ No | ✅ Yes |
| Go struct tags | ✅ Yes | ✅ Yes | ⚠️ Limited | ✅ Yes |
| Unicode identifiers | ✅ Yes | ⚠️ Limited | ⚠️ Limited | ⚠️ Limited |

---

## 🔗 Project Links

- **[TulipScript](https://github.com/nathansandev/tulipscript)** - Main language repository
- **[Garden](https://github.com/nathansandev/tulipscript/tree/main/cmd/garden)** - Package manager powered by tlps
