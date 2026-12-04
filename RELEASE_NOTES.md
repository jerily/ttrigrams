# Release notes

## Unreleased

- Tcl 9 adds `create -unit codepoint` to build Unicode trigram postings once. Search inherits the index unit.
- Byte indexes keep the v1 format. Code-point indexes save decoded documents and postings in v2.

## 0.2.0 — 2026-11-07

- Add portable binary snapshots and direct C/Tcl loading of built indexes.
- Validate snapshot structure before installing commands.

## 0.1.0 — 2026-11-04

- Add immutable trigram indexes, substring verification, and typo suggestions.
- Export a static C library and Tcl 8.6/9.x bindings using Tcl stubs.
- Include shared/static, reference-search, and symbol checks.
