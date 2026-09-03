# Agent Guide for tlps

This document provides essential information for AI agents working in the tlps codebase.

## First Rules

- Read existing code before editing. Match local patterns.
- Prefer small, concrete changes over large refactors.
- Use provided build tools (Makefile, scripts, etc.) for standard workflows.
- Always verify changes work before considering them complete.
- When uncertain, ask for clarification rather than making assumptions.
- Never use em dashes (—). Use commas, colons, or parentheses instead.

## CRITICAL: No Autonomous Installs, Downloads, or Dependencies

You are FORBIDDEN from:
- Installing skills, plugins, MCP servers, or packages on your own.
- Downloading anything from the internet (`webfetch`, `curl`, `wget`, `git clone`, package managers).
- Adding dependencies to manifest files (`go.mod`, `package.json`, etc.) without explicit approval.
- Writing plan tasks or todos that involve "download", "install skill", or "set up MCP".

**If something external is needed**: STOP and ask. Create a blocker in `dev/blockers/` if unresolved. Violation = immediate halt.

## CRITICAL: Secrets & Environment Variables — ABSOLUTELY FORBIDDEN

⚠️ **This is the most important rule in this file. Violation exposes sensitive credentials.**

You MUST treat all secrets, credentials, tokens, and environment variables as strictly off-limits. Under no circumstances read, display, transmit, or log them.

### What you must NEVER read or expose

1. **Environment variables** — Never read (`env`, `echo $VAR`, `printenv`, `os.Getenv`) any variable, especially those containing `KEY`, `TOKEN`, `SECRET`, `PASSWORD`, `AUTH`, or whose value looks like a credential (long random string, JWT, base64 blob). Also never read `PATH`, `HOME`, `SHELL`, `USER`, `PWD`.

2. **Secret/credential files** — Never read: `.env*`, `keys/`, `secrets/`, `*.pem`, `*.key`, `*.cert`, `*credentials*`, `*secret*`, `*token*`, `service-account*`, `~/.ssh/`, `~/.aws/`, `~/.gcp/`.

3. **Config files with embedded credentials** — Do not read config files whose contents may contain secrets unless the task explicitly requires analyzing config structure and you have confirmed no credentials are embedded. Use targeted extraction instead of reading the full file.

### What to do instead

- To check if a variable is **set** (not its value): `test -n "${VAR_NAME+x}" && echo "set" || echo "unset"`
- To know which provider is configured: ask the user or read only non-sensitive config parts.
- **If you accidentally expose a secret**: stop immediately, never include it in output, warn the user to rotate it.

### Why this matters

AI output is sent to remote servers, logged, and may train models. Reading an env var = exfiltrating it. **First violation**: halt and warning. **Second**: session terminated.

## Project Overview

tlps (Typed Language for Portable Schemas) is a declarative, schema-driven data format parser for `.tlps` files. The current development contract is `TLPS v0.3.0`. It uses `const` declarations, `struct` definitions, backward-only constant references, and an optional final `default name;` selector. Every top-level constant remains in the implicit document root.

### Key Characteristics

- **Zero external dependencies**: Go uses only its standard library; C, C++, and Rust implementations use their language standard libraries unless an approved plan explicitly changes that boundary.
- **encoding/json familiarity**: The public API retains familiar `Unmarshal`, `Marshal`, `NewDecoder`/`Decoder`, and `NewEncoder`/`Encoder` entry points, with explicit document and named-value APIs.
- **Single-pass declarations**: Struct definitions and referenced constants must appear before the declarations that use them.
- **Exact numbers**: Numeric lexemes are preserved as `Number` values and converted directly to signed, unsigned, or floating targets with overflow and fraction checks in every implementation.
- **Portable lexer**: UTF-8 strings and source are validated, while identifiers follow the portable ASCII grammar.
- **Optional semicolons and trailing commas**: Both `const host = "localhost";` and `const host = "localhost"` are accepted. Trailing commas allowed in arrays, maps, and struct instantiations.

### Dependencies

- **Required**: Go 1.21+, CMake 3.20+, an approved C compiler, and an approved C++ compiler.
- **Conditional**: Rust and Cargo are required when `rust/Cargo.toml` exists.
- **Available when needed**: `go-staticcheck` (for Go static analysis)

## Essential Commands

### Building

```bash
# Build all available implementations
make build

# Explicit multi-language build target
make build-all

# Format the Go implementation
make fmt
```

### Testing

This project uses `make test` for final testing. Run it in a separate session
after all implementation edits are complete, never between edits.

### Test file organization

- Every unit test file must match an implementation file: `<implementation>.go` and `<implementation>_test.go`.
- Place shared-behavior tests in the matching implementation test file, not in a new feature-only test file.
- Put shared specification fixtures under `tests/fixtures/spec/valid/`, `tests/fixtures/spec/invalid/`, `tests/fixtures/spec/canonical/`, and `tests/fixtures/spec/limits/`.
- Put native specification test runners under each implementation's test tree: `c/tests/spec/`, `cpp/tests/spec/`, `rust/tests/spec/`, and `go/tests/spec/`.
- Put the shared fuzz corpus under `tests/fixtures/fuzz/lexer/`, `tests/fixtures/fuzz/parser/`, and `tests/fixtures/fuzz/marshal/`. Parser seeds include semantic-validation cases. Keep native fuzz harnesses under `c/fuzz/`, `cpp/fuzz/`, `rust/fuzz/`, and `go/fuzz/`.
- Use `testdata/` only for implementation-local fixtures. It is not the shared specification or fuzz-corpus location.

### Static analysis

```bash
# Run static analysis when available or requested
make staticcheck
```

## Code Organization

The repository has two distinct layers: **project source** (varies per project) and the **development workflow** (`dev/`, fixed across all projects).

### Project Source Layout

```
[project-root]/
├── c/                      # Native C implementation and C ABI
├── cpp/                    # Independent C++ implementation
├── rust/                   # Independent Rust implementation
├── go/                     # Independent Go implementation
│   ├── lexer/
│   ├── token/
│   ├── fuzz/
│   └── go.mod
├── tests/fixtures/         # Shared specification and fuzz fixtures
│   ├── spec/
│   │   ├── valid/
│   │   ├── invalid/
│   │   ├── canonical/
│   │   └── limits/
│   └── fuzz/
│       ├── lexer/
│       ├── parser/
│       └── marshal/
├── bindings/               # Future secondary-language bindings over the C ABI
├── docs/                   # Normative and public documentation
├── Makefile                # Root implementation orchestration
├── README.md               # Repository documentation
└── LICENSE                 # BSD 3-Clause
```

### Development Workflow (fixed — do NOT rename or restructure)

The `dev/` tree below is the standardized development workflow. It is identical across all projects. **Do not rename folders, change paths, or add project-specific subfolders here.** Only the contents (plan/issue/task files) change per project.

```
[project-root]/
└── dev/                        # Development workflow (FIXED structure)
    ├── plans/                  # Active implementation plans (kebab-case filenames)
    ├── blockers/               # Blocker documentation ({task-id}.md)
    ├── issues/                 # Active drift/bug/improvement reports
    │   ├── critical/           # Must-fix: correctness, security, broken behavior
    │   ├── high/               # Important but non-blocking: architecture, tooling
    │   ├── medium/             # Quality-of-life: documentation gaps, minor fixes
    │   └── low/                # Nice-to-have: optimizations, polish
    └── done/                   # Archive of completed work
        ├── plans/              # Completed plans (moved here when finished)
        └── issues/             # Completed issues (same severity subfolders)
            ├── critical/
            ├── high/
            ├── medium/
            └── low/
```

### Development Artifacts

- All plans go in `dev/plans/{kebab-case-name}.md`
- All blockers go in `dev/blockers/{task-id}.md`
- All issues go in `dev/issues/{severity}/{kebab-case-name}.md` where `{severity}` is one of `critical`, `high`, `medium`, `low`. Include frontmatter (title, status, impact, category, created, last_updated, author) and sections for Problem Statement, Affected Code, Proposed Solution, Phases, Risks, and Success Metrics. Issues document drift, bugs, and improvement opportunities distinct from feature work in `dev/plans/`.
- All documentation files should end with a `Last reviewed: YYYY-MM-DD` footer so freshness is visible at a glance.
- Date fields (`created`, `last_updated`, `Last reviewed` footers) must use the actual current date obtained by running `date +%Y-%m-%d` when needed. Do not hardcode or guess dates.
- Use kebab-case for all filenames.
- When a plan or issue is fully completed, move it to `dev/done/plans/` or `dev/done/issues/{severity}/` respectively.

### Documentation Standards

- Use Mermaid for complex diagrams, ASCII for simple ones
- Maximum information density — no filler words

## Git Workflow (Read-Only)

**Git Commands are FORBIDDEN**
- Never execute ANY git write operations (`git add`, `git stash`, `git commit`, `git push`, `git pull`, `git merge`, `git rebase`, `git checkout`, `git branch`, `git reset`, `git fetch`, `git cherry-pick`, `git tag`, `git blame`, `git clean`, `git restore`, `git revert`, `git submodule`).
- Provide instructions for manual execution only
- All git read operations (status, log, diff, show, branch -l, etc.) are allowed

## Testing Patterns

### Test Structure

Tests follow a consistent pattern with subtests:

```go
func TestUnmarshalBasicTypes(t *testing.T) {
    tests := []struct {
        name  string
        input string
        want  Config
    }{
        {"string field", `const c = {name = "test"}`, Config{Name: "test"}},
        {"number field", `const c = {count = 42}`, Config{Count: 42}},
    }

    for _, tt := range tests {
        t.Run(tt.name, func(t *testing.T) {
            var got Config
            if err := Unmarshal([]byte(tt.input), &got); err != nil {
                t.Fatalf("unexpected error: %v", err)
            }
            if got != tt.want {
                t.Errorf("got %v, want %v", got, tt.want)
            }
        })
    }
}
```

### Test Helpers

Use centralized helpers from `tlps_test.go`:

- `assertUnmarshalOK(t, input, &v)` -- fails on any error
- `assertUnmarshalError(t, input, &v, sentinel)` -- fails if no error or sentinel mismatch
- `assertPositionalError(t, err, mustContain...)` -- verifies `tlps:line:col` prefix

### Test Output Logs

Failed tests write detailed logs to `[TEST_LOG_DIR]/<package>/<testfile>.log`.
Logs contain: source code, expected output, actual output -- useful for debugging without re-running tests.

## Code Style and Conventions

### Naming Conventions

- **Exported identifiers**: PascalCase (`Unmarshal`, `Marshal`, `NewDecoder`, `ErrUnknownField`)
- **Unexported identifiers**: camelCase (`decoder`, `newDecoder`, `nextToken`, `parseValue`)
- **Struct tags**: Use the `tlps` tag key (e.g., `tlps:"host"`, `tlps:"port"`)
- **Test names**: `Test<FunctionName><Scenario>` with descriptive subtest strings
- **Package names**: lowercase single word (`tlps`, `token`, `lexer`)

### Error Handling

- **Sentinel errors** for `errors.Is()` matching: `ErrDuplicateStructDefinition`, `ErrDuplicateField`, `ErrUnknownField`, `ErrUnknownStruct`, `ErrStructConstConflict`
- **Custom error types** with positional context: `decodeError` wraps line:col, message, source context with caret marker, and optional sentinel
- **Error context** shows offending source line:
  ```
  tlps: 3:20: field 'unknownField' not defined in struct 'Weapon'

     3 | const w = Weapon{unknownField = 1}
                         ^
  ```
- **Null handling**: Null can only be assigned to pointer types or interfaces; assigning null to a non-pointer produces a clear error suggesting the pointer type.

### Comment Standards

**Package-Level Comments:**
Do not modify existing package-level comments unless:
- Creating a new package, or
- Explicitly instructed with clear specification
Preserve all existing package documentation to avoid confusion.

**Code Comments:**
Write professional, technical comments only.
No conversational or draft/dev comments permitted in code.
All comments must be production-ready and formally written.

## Development Workflow

### Before Making Changes

1. Read relevant files and understand current behavior
2. Identify which module/component owns the feature
3. Check where state is managed
4. Consider rollback, audit, and side effects
5. Plan atomic, testable steps

### While Making Changes

1. Make small, incremental changes
2. Test frequently
3. Follow existing patterns
4. Add tests for new functionality
5. Update documentation

### After Making Changes

1. Format code
2. Run linters
3. Verify all tests pass
4. Update relevant documentation

### Making Changes

1. **Understand the target**: Which component/layer does this affect?
2. **Locate files**: Use search tools to find relevant code
3. **Check platform constraints**: Are there platform-specific files?
4. **Write tests first**: Add tests to the appropriate test directory
5. **Implement**: Follow existing patterns in similar code
6. **Test**: Run the test suite to verify

## Issue Creation Protocol

When working on implementation tasks, agents may encounter bugs, drift, or improvement opportunities that are out of scope for the current task. Follow this protocol to decide whether to fix immediately or document for later work.

### When to Fix Immediately

Fix the issue directly if it meets these criteria:
- Directly related to the current task
- Small and well-understood (under 30 minutes of work)
- Has clear acceptance criteria
- Blocks completion of the current task
- Affects critical functionality (correctness, security, data integrity)

### When to Create an Issue

Create an issue file in `dev/issues/` if it meets any of these criteria:
- Out of scope for the current task
- Requires significant investigation (over 30 minutes)
- Complex and needs careful planning
- Non-critical (doesn't block current work)
- Affects non-essential features
- Could introduce regressions in other areas
- Needs design discussion

### Issue Creation Process

1. **Determine severity** based on impact:
   - `critical`: Broken core functionality, security issues, data loss
   - `high`: Important features not working, affects multiple tests
   - `medium`: Quality-of-life issues, documentation gaps
   - `low`: Nice-to-have improvements, minor optimizations

2. **Create the issue file** in `dev/issues/{severity}/{kebab-case-name}.md`
   - Use the frontmatter template (title, status, impact, category, created, last_updated, author)
   - Include sections for: Problem Statement, Affected Code, Proposed Solution, Phases, Risks, Success Metrics
   - Use descriptive filenames that summarize the issue

3. **Keep current work focused**
   - Complete the original task as planned
   - Don't mix the issue fix with the current task
   - Update the plan file to reference the new issue if applicable

### Examples

**Fix immediately:**
- Dead code removal that's clearly unreachable
- Typo in error message
- Syntax error causing compilation failure
- Off-by-one error in a loop you're already modifying

**Create an issue:**
- Discovered a bug in an unrelated module while working on a feature
- Found performance issues in a core function while implementing something else
- Noticed missing documentation for an existing feature
- Identified that error messages could be more helpful but the current ones work

## When You're Stuck

1. **Search the codebase**: Use search tools to find relevant code by keyword
2. **Check tests**: Similar features may have tests showing usage patterns
3. **Read docs**: Check `docs/` for guides and examples
4. **Review samples**: Check `samples/` for working examples
5. **Check platform constraints**: Ensure you're editing the right platform file
6. **Run with debug flags**: Enable verbose/debug output to trace execution flow

## Code Review Priorities

- **Safety**: No dangerous operations without confirmation
- **Correctness**: Ensure code does what it's supposed to
- **Performance**: Avoid unnecessary allocations or slow operations
- **Testing**: Good coverage for core logic
- **Documentation**: Clear comments and docs
- **Maintainability**: Follow existing patterns


---

Remember: This is a living document. Update it when you discover new patterns or gotchas. Help future agents by documenting your findings.

Last reviewed: 2026-09-03
