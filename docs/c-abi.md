# C ABI

The C implementation is a supported consumer-facing interface for C and C++
applications and for future language bindings. It exposes a stable ABI through
the installed headers in `c/include/tlps/`.

## ABI identity and negotiation

The current ABI version is 1.0. The language contract is `v0.4.0-target`, the
public baseline is `v0.3.0`, and the canonical format version is `v1`. Query
compatibility at runtime with `Tlps_Abi_GetInfo`, `Tlps_Abi_GetVersion`, or
`Tlps_Abi_GetCapabilities`. Use `Tlps_Abi_Negotiate` with the ABI version and
capability bits required by the application; it reports version or capability
mismatches with `TLPS_STATUS_VERSION_MISMATCH` or
`TLPS_STATUS_CAPABILITY_MISMATCH`.

## Headers and inclusion

The installed `include/tlps/` headers are:

| Header | Purpose |
|---|---|
| `abi.h` | ABI identity, statuses, common types, views, and negotiation |
| `allocator.h` | Allocator callbacks and owned-buffer release |
| `document.h` | Contexts, limits, parsing, and document operations |
| `value.h` | Value inspection, exact numbers, and iterators |
| `schema.h` | Declarations, types, fields, enums, and unions |
| `diagnostic.h` | Parse diagnostics and related source spans |
| `encode.h` | Canonical document and value encoding |

Include the headers as `#include <tlps/document.h>` (and other needed
`<tlps/...>` headers) from either C or C++. The public declarations use C
linkage when included from C++. The optional C-only conversion interface is
not installed and is not part of the supported ABI.

## Lifetime and allocation

A context owns resources used to create documents. A successful document owns
a private copy of its input and semantic storage. Values, schema objects,
types, declarations, fields, enum members, iterators, and views obtained from a
document are borrowed and remain valid only until that document is released.
Release a document before its context. Text and byte views are length-delimited,
not NUL-terminated.

The allocator supplied at context creation is copied and used for that
context's owned allocations. Its callbacks and user data must remain valid
until all objects created by that context have been released. Release owned
buffers with the matching allocator. In particular,
`Tlps_Value_CopyNumber` output is released with
`Tlps_Allocator_ReleaseBuffer`, while encoded buffers are released with
`Tlps_EncodedBuffer_Release`.

## Extensible records

Public option, information, and result records include a `struct_size` field.
Initialize options with their corresponding `*_Init` function when available,
or set `struct_size` to `sizeof(record)` before calling APIs that fill or accept
the record. The ABI supports appropriately sized extended records; callers
should not depend on reserved fields or bytes beyond the documented members.

## Exact numbers

Number values preserve their source spelling. `Tlps_Value_GetNumber` returns a
borrowed view of the exact lexeme, and `Tlps_Value_CopyNumber` returns a copied
owned buffer. Consumers that require numeric conversion should apply explicit
range and precision checks rather than assuming parsing converts values to a
machine number. Canonical encoding is deterministic and preserves exact number
lexemes.

## Compatibility and versioning

The public header declarations, record layouts, function behavior, and ABI
version define compatibility. Negotiate the ABI major/minor and required
capability bits through the public API instead of inferring support from
implementation details. A major ABI change requires consumer-visible version
negotiation; optional functionality is identified through capabilities. The
ABI version and capability bits are the supported runtime compatibility
mechanism.

Last reviewed: 2026-09-24
