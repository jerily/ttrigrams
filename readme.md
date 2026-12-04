# ttrigrams

Trigram substring search and typo suggestions for C and Tcl.

## Rules

- Index documents in the chosen unit. Preserve case and punctuation.
- Union unique-trigram postings, then verify candidates against text substrings.
- Accept up to two Levenshtein edits. Suggestions require a shared trigram;
  queries shorter than three search units use literal matching only.
- Callers own case folding, result ranking, and application policy.

## Tcl

```tcl
package require ttrigrams 0.3.0
set index [::ttrigrams::create descriptions {{web server} {encryption toolkit}}]
$index search encrytion
# {document 1 distance 1 shared_trigrams 5 query_trigrams 7}
$index search web 0   ;# literal matches only
$index destroy
```

`search query ?max_distance?` defaults to 2. Document IDs are zero-based input
positions. Results follow document order. Coverage is the number of distinct
shared trigrams divided by the number of distinct query trigrams. Queries
shorter than three units use literal matching and return zero for both counts.

On Tcl 9, `create -unit codepoint` builds postings for three Unicode code points
and keeps the decoded documents for substring matching. Search inherits the
unit for both coverage and edit distance. An explicit search unit must match
the index. Both commands also accept `--unit`.

```tcl
set index [::ttrigrams::create -unit codepoint docs {caféteria}]
$index search cafeteria 1
# {document 0 distance 1 shared_trigrams 4 query_trigrams 7}
$index destroy
```

Omitting `-unit` at creation builds the original byte index on Tcl 8.6 and 9.
Code-point matching preserves combining marks and rejects embedded NUL and
surrogate code points.

## Build and C API

Requires C11, CMake 3.18+, and Tcl 8.6 or 9.x headers/stubs for the extension.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix /your/prefix
```

Shared modules use Tcl stubs without linking the Tcl runtime. Set
`TCL_INCLUDE_PATH`, `TCL_STUB_LIBRARY`, and `TCL_TCLSH` for a custom Tcl install.
`BUILD_SHARED_LIBS=OFF` builds a wrapper for embedding; `TTRIGRAMS_BUILD_TCL=OFF`
builds only the static C library. Static embedding tests also need `TCL_LIBRARY`.

Use `find_package(ttrigrams 0.3 CONFIG REQUIRED)`, link `ttrigrams::core`, and
include `ttrigrams.h`. `ttrigrams_create` copies input texts; `ttrigrams_search`
visits matches; `ttrigrams_destroy` releases the index. Creation returns NULL
on invalid input/allocation failure; search returns -1, or propagates a nonzero
visitor result. Visitors must not destroy the index. Immutable indexes support
concurrent reads; the wrapper belongs to its Tcl interpreter.

Texts are limited to 4096 bytes and queries to 255 bytes. The Tcl wrapper
rejects embedded NUL. Corpus-size limits belong to the application.

## Index snapshots

`$index serialize` returns a binary Tcl byte array.
`::ttrigrams::load command_name bytes` restores a new command directly from the
snapshot, rejecting existing commands and malformed or unknown-format data.
Read and write snapshots with binary channels (`open path wb` / `open path rb`).
The caller owns file IO; loading never evaluates Tcl or rebuilds the index.

Byte indexes use the original v1 format. Existing exports load directly, and
older releases can read new byte exports. To switch to code points, build once
from the source texts with `create -unit codepoint`. Tcl 9 writes v2 for these
indexes and restores the decoded documents and postings directly on load.

Both formats use big-endian integers. The header contains `TTRIG\0`, a version
byte, a reserved zero byte, and 32-bit document and posting counts. A document
starts with a 32-bit unit count. Postings are sorted by trigram then document ID.

| Version | Document units | Posting |
| --- | --- | --- |
| 1 | Raw bytes | Three bytes, then a 32-bit document ID |
| 2 | 32-bit Unicode scalar values | Three 21-bit scalars packed into a 64-bit integer, then a 32-bit document ID |

The public C API reads and writes v1 with `ttrigrams_load` and
`ttrigrams_serialize`. Release serialized buffers with `free()`. Tcl snapshots
are limited to `INT_MAX` bytes. `$index count` includes empty and duplicate
documents.

## Security

### Surface
C byte strings, Tcl commands and binary snapshots; no filesystem, network or
script evaluation in the extension.

### Protections
Text and query limits bound search work per document. Snapshot loading checks
lengths, allocation arithmetic, NUL bytes, document references and strict posting
order before publishing an index. It restores postings without regenerating or
sorting grams; trusted producers remain responsible for posting completeness.

### Pending
Callers bound corpus sizes, snapshot bytes and request rates for their workload.
