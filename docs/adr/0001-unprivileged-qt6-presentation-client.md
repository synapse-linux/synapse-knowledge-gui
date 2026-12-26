<!-- SPDX-License-Identifier: MIT -->
# ADR-0001: Standalone Unprivileged Qt 6 Widgets Client Without Parser, SQLite, or Write Authority

- **Status:** Accepted
- **Date:** 2026-08-29

## Context

Synapse Knowledge's vault indexing, full-text search, Markdown semantic
presentation, lossless file mutation, and interactive graph rendering are
authored as independent CLI tools (`synapse-knowledge`, `synapse-doc`,
`synapse-editor`, and `synapse-chart`) that must remain fully functional in
headless, terminal, and SSH workflows without Qt or a compositor.

Embedding a Markdown parser, SQLite FTS5 reader, graph layout engine, or direct
file-publication logic inside the desktop GUI would duplicate security-sensitive
parsers, introduce divergent vault state or partial-write bugs, and couple CLI
authorities to a GUI toolkit.

## Decision

1. Maintain `synapse-knowledge-gui` as a separate, independently buildable and
   removable C++17 **Qt 6 Widgets** process (`Qt6Core`, `Qt6Gui`,
   `Qt6Widgets`; zero QML in `0.1.0-alpha.6`) with no link-time dependency on
   any private provider library.
2. Invoke `synapse-knowledge`, `synapse-doc`, `synapse-editor`, and
   `synapse-chart` strictly through bounded direct-argv `QProcess` executions
   (`gui/json_command.cpp`) in isolated process sessions (`setsid()`), under
   deterministic `LC_ALL=C.UTF-8` / `LANG=C.UTF-8`, with explicit output caps,
   wall-clock timeouts, and whole-process-group `kill(-pgid, SIGKILL)` teardown.
3. Validate every provider response fail-closed against exact schema majors,
   exact JSON key sets, bounded string/integer ranges, UTF-8 boundaries, SHA-256
   digests, and aggregate counts before updating read-only Qt presentation
   models (`NoteModel`, `SearchResultModel`, `BacklinkModel`) or native
   `QTextDocument` previews (zero HTML, JavaScript, or remote media).
4. Restrict the GUI's filesystem writes exclusively to private mode-`0700`
   `QTemporaryDir` staging directories (`planDirectory_` and `derivedDirectory_`,
   files created mode `0600` and removed after use); every vault publication
   belongs to `synapse-editor`.

## Consequences

- **Positive:** Removing `synapse-knowledge-gui` cannot break vaults, derived
  indexes, or CLI/SSH workflows; parser and write bugs stay isolated inside
  single authoritative binaries; hostile or malformed provider outputs fail
  closed without corrupting vault files.
- **Negative / Trade-offs:** Every read, preview, search, and edit-plan step
  incurs process-spawn and JSON serialization overhead across up to four
  executables.
- **Future obligation:** Future alignment with the Synapse workspace graphical
  plugin standard (QML presentation over owned typed Qt bridges) remains a
  tracked technical-debt migration item (see arc42 §11).
