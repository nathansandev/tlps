# 🌷 tlps

> **Declarative, schema-driven data format**

A type-safe, declarative data format that uses `.tlps` files with a simple, readable syntax based on `const` declarations. It provides schema validation, type safety, and structured data modeling, but is not a drop-in replacement for `encoding/json`.

The current development contract is `TLPS v0.3.0`. It uses an implicit
document root containing every top-level constant and an optional final
`default name;` selector. The selector only chooses the convenience default
decode target and never changes the root or named values.

---

## ✨ Why tlps?

**tlps** combines declarative syntax with type safety to provide a readable,
self-documenting data format. Unlike traditional data formats, tlps provides:

- 🎯 **Declarative Syntax**: Write data using `const` declarations, clean, readable, and self-documenting
- 🔒 **Type Safety**: Compile-time guarantees with automatic struct mapping
- 💬 **Documentation-First**: Comments support means your schema documents itself
- 🌍 **Unicode Strings**: UTF-8 strings are supported, while identifiers use the portable ASCII grammar
- ⚡ **Developer Experience**: Familiar Go API with explicit document and named-value operations

---

## 📦 Installation

```bash
go get github.com/nathansandev/tlps/go
```

## Implementations and Build

The repository contains independent implementation boundaries for C, C++, Rust,
and Go. The C implementation owns the public C ABI for future bindings; the
other implementations do not wrap or link to C.

Shared specification fixtures live under `tests/fixtures/spec/valid/`,
`tests/fixtures/spec/invalid/`, `tests/fixtures/spec/canonical/`, and
`tests/fixtures/spec/limits/`.
Shared fuzz inputs live under
`tests/fixtures/fuzz/lexer/`, `tests/fixtures/fuzz/parser/`, and
`tests/fixtures/fuzz/marshal/`. Parser seeds also exercise semantic validation.
Native harnesses remain inside their implementation directories. See the
[shared fixture contract](tests/fixtures/README.md) for companion formats,
runner ownership, and fixture maintenance.

The root `Makefile` orchestrates Go, CMake, and Cargo when the corresponding
implementation is available:

```bash
make build
make test
make fmt
make vet
```

Go source and tests are under `go/`, with module path
`github.com/nathansandev/tlps/go`. C and C++ use `c/CMakeLists.txt` and
`cpp/CMakeLists.txt` respectively.

### C API

The C implementation exposes the stable ABI through seven installed headers
under `c/include/tlps/`. A C consumer creates a `Tlps_Context`, parses a memory
or callback input with `Tlps_Document_ParseMemory` or
`Tlps_Document_ParseCallback`, inspects borrowed values through
`Tlps_Document_Value` and `Tlps_Value_*`, then releases the document before its
context. Views are not NUL terminated and become invalid when their owner is
released.

`Tlps_Value_CopyNumber` returns an exact lexeme in an owned buffer released by
`Tlps_Allocator_ReleaseBuffer`. Canonical output is available through
`Tlps_Document_EncodeCanonical` or the owned `Tlps_EncodedBuffer` path. The
optional callback conversion API is C-only, lives under `c/internal/`, and is
not installed or part of the stable ABI.

The runnable C demo is `c/examples/basic.c`. Examples are standalone,
user-facing programs: they do not consume shared test fixtures and are not used
as tests. Tests independently exercise each implementation's behavior, using
the shared fixtures under `tests/fixtures/spec/` where supported. The C ABI,
supported headers, ownership rules, and compatibility guarantees are
documented in [`docs/c-abi.md`](docs/c-abi.md). See the C and C++ implementation
READMEs for their test organization.

---

## 📄 File Extension

**`.tlps`** = **TLPS** **document**

| Extension | Purpose |
|-----------|---------|
| `.tlps` | Declarative, schema-driven TLPS data |

---

## 🎯 Quick Start

### Basic Usage

```go
package main

import (
    "fmt"
    "github.com/nathansandev/tlps/go"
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
package main

import (
    "fmt"
    "os"

    "github.com/nathansandev/tlps/go"
)

func main() {
    path := "project.tlps"
    defer os.Remove(path)
    if err := os.WriteFile(path, []byte(`const name = "demo";`), 0600); err != nil {
        panic(err)
    }
    doc, err := tlps.ParseFileWithLimits(path, tlps.DefaultLimits())
    if err != nil {
        panic(err)
    }
    var config struct {
        Name string `tlps:"name"`
    }
    if err := doc.Decode(&config); err != nil {
        panic(err)
    }
    fmt.Println(config.Name)
}
// Output:
// demo
```

`ParseFile` uses `DefaultLimits`. Use `ParseFileWithLimits` for untrusted files
or applications that need a smaller input, depth, declaration, collection,
string, or conversion budget.

Older releases exposed `UnmarshalFile`. Migrate by calling `ParseFile` (or
`ParseFileWithLimits`) and then `Decode`, `DecodeNamed`, or `DecodeDefault`.
Callers that previously used `return` with `Unmarshal` must replace it with a
final `default name;` declaration and call `UnmarshalDefault` or
`DecodeDefault`; plain `Unmarshal` now decodes the complete root.
The old `token.RETURN` selector was replaced by the final `default name;`
declaration, and callers that used the token package must switch to
`token.DEFAULT`.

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

Anonymous Go fields are structural fields in TLPS, not promoted fields. An
anonymous `Base` field is encoded as `base` by lowerCamelCase, or by its
explicit `tlps` tag, and its contents remain nested:

```go
package main

import (
    "fmt"

    "github.com/nathansandev/tlps/go"
)

type Base struct {
    Host string `tlps:"host"`
}

type Config struct {
    Base
    Port int `tlps:"port"`
}

func main() {
    var config struct {
        Config Config `tlps:"config"`
    }
    if err := tlps.Unmarshal([]byte(`const config = { base: { host: "localhost" }, port: 8080 };`), &config); err != nil {
        panic(err)
    }
    fmt.Printf("%s %d\n", config.Config.Host, config.Config.Port)
}
// Output:
// localhost 8080
```

The corresponding marshaled object is
`config: { base: { host: "localhost" }, port: 8080 }`. Flattened input with
`host` beside `port` is rejected as an unknown field.

Marshal rejects active reference cycles instead of recursing indefinitely.
Shared pointers, maps, or slices are allowed when they are reused by separate
acyclic branches:

```go
package main

import (
    "fmt"

    "github.com/nathansandev/tlps/go"
)

type Node struct {
    Next *Node `tlps:"next"`
}

func main() {
    node := &Node{}
    node.Next = node
    _, err := tlps.Marshal(struct {
        Node *Node `tlps:"node"`
    }{Node: node})
    fmt.Println(err)
}
// Output:
// tlps: cannot marshal cyclic value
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
2. Untagged Go field names → lowerCamelCase (e.g., `HostName` → "hostName")
3. Exact Go field name, retained for compatibility

Initialisms are treated as one word, so `URL` becomes `url` and `HTTPServer`
becomes `httpServer`. When marshaling, the resulting top-level name must be a
valid TLPS identifier. Explicit tags that are invalid top-level names are
rejected, while invalid nested object keys are quoted.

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
Parses TLPS data and decodes the complete implicit root into `v`.

### `Parse(data []byte) (*Document, error)`
Parses a document whose root contains every top-level `const` in source order.

### `ParseFile(path string) (*Document, error)`
Reads and parses a `.tlps` file.

### `ParseFileWithLimits(path string, limits Limits) (*Document, error)`
Reads and parses a file with bounded input reading before allocation. File and
limit errors use the `tlps:` error prefix.

### `Document` decoding
`Names` and `Has` inspect root children. `DecodeNamed` selects one child by
exact name. `DecodeDefault` selects the child named by a final `default name;`
declaration. The selector never changes the root.

Every top-level `const` remains in the implicit root. References are
backward-only and are shared internally while parsing. Generic map and
interface decoding receives defensive deep copies. Each decode uses one
traversal budget for typed and generic values, enforcing `MaxValueNodes` and
`MaxDepth`; `Decode` aggregates the budget across all root constants, while
`DecodeNamed` and `DecodeDefault` each start a fresh budget. Typed decoding
retains source positions for type and unknown-field diagnostics.

`Decode` is strict for structs: every top-level const must match a destination
field, otherwise it returns `ErrUnknownField`. Use `DecodeNamed` when a
document contains multiple named values but only one belongs to a destination.

`UnmarshalNamed` and `UnmarshalDefault` are byte-slice convenience forms.

### `Number`
Generic map and interface decoding preserves number spelling as `Number`.
Use `Int64`, `Uint64`, or `Float64` for explicit conversion.

### `Marshal(v any) ([]byte, error)`
Returns the tlps encoding of `v`.

Top-level names must be valid TLPS identifiers. Nested object keys that are not
identifiers are quoted. `Number` values are validated before emission, maps
must have string keys, non-finite floating-point values are rejected, and
active reference cycles are rejected with `tlps: cannot marshal cyclic value`.
Anonymous Go fields are emitted as named nested fields, never flattened.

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
| TLPS syntax | ✅ Yes | ❌ No | ❌ No | ❌ No |
| Schema validation | ✅ Yes (structs) | ❌ No | ❌ No | ❌ No |
| Unambiguous types | ✅ Yes | ⚠️ Number/float | ⚠️ Number/float | ✅ Yes |
| Clear error messages | ✅ Yes | ⚠️ No | ⚠️ No | ✅ Yes |
| Go struct tags | ✅ Yes | ✅ Yes | ⚠️ Limited | ✅ Yes |
| Unicode identifiers | ❌ No, ASCII only | ⚠️ Limited | ⚠️ Limited | ⚠️ Limited |

---

Last reviewed: 2026-10-31
