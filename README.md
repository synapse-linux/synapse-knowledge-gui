<!-- SPDX-License-Identifier: MIT -->
# Synapse Knowledge GUI

[![License](https://img.shields.io/badge/license-MIT-blue)](LICENSE)
[![Version](https://img.shields.io/badge/version-0.1.0--alpha.6-informational)](CHANGELOG.md)
[![Stack](https://img.shields.io/badge/C%2B%2B17-Qt%206%20Widgets-41cd52)](Makefile)

Unprivileged C++17 **Qt 6 Widgets** desktop presentation client for the
independent Synapse knowledge CLI tools. It is a thin presentation process
with zero Markdown parser, SQLite index, graph layout engine, QML runtime, or
direct file-write authority; removing it leaves all CLIs, SSH workflows, vaults,
and derived indexes unaffected.

## Key Features

- **Bounded four-provider orchestration** — invokes `synapse-knowledge`,
  `synapse-doc`, `synapse-editor`, and `synapse-chart` via direct-argv
  `QProcess` in isolated process sessions (`C.UTF-8`), accepting only exact-major
  JSON contracts.
- **Vault inventory & debounced private search** — browses vault notes and
  backlinks, and runs 300 ms debounced full-text queries (top 50 ranked results
  with source-hash-bound plain-text snippets).
- **Lossless source editing & live preview** — preserves exact UTF-8 bytes,
  UTF-8 BOM, and dominant line endings via UTF-16 ↔ UTF-8 byte-range projection
  (`source_projection.cpp`), paired with native `QTextDocument` semantic
  preview from `synapse-doc` (no HTML/JavaScript or remote media).
- **Atomic note & backlink workflows** — supports exclusive note creation
  (`Ctrl+N`), namespace-only rename (`F2`), and two-phase **Rename and rewrite
  backlinks** (Doc semantic validation → Editor rename → dry-run preview →
  single non-retrying all-or-nothing CAS write).
- **Bounded local attachment import & graphs** — imports local files up to
  64 MiB through `synapse-editor` (`fail` or `deduplicate` collision policy,
  no remote fetch or Markdown rewriting) and opens depth-2 local graphs in
  `synapse-chart`.
- **64-locale catalog pipeline with RTL support** — embeds 64 pinned `.qm`
  catalogs via QRC (`en_US` complete with 89 stable IDs; 63 explicitly
  unfinished development fallbacks pending human review).

## Quick Start

### Prerequisites

- C++17 compiler (GCC or Clang), `make`, `pkg-config`, Python 3
- Qt 6 Core, Gui, Widgets, and Qt 6 build tools (`qmake6`, `moc`, `rcc`, `lrelease6`)
- Qt 6 Test (required only for `make test`)
- Authoritative provider binaries: `synapse-knowledge`, `synapse-editor`,
  `synapse-doc`, and `synapse-chart`

### Build, Test, and Run

```sh
make
make test \
  KNOWLEDGE_BINARY=/path/to/synapse-knowledge \
  EDITOR_BINARY=/path/to/synapse-editor \
  DOC_BINARY=/path/to/synapse-doc \
  CHART_BINARY=/path/to/synapse-chart
./build/synapse-knowledge-gui --vault /path/to/vault
```

Production discovery resolves sibling executables next to the binary or
`/usr/bin`. CLI `--*-provider` flags are for isolated development and
qualification only.

## Documentation

- **[User Manual](docs/usermanual/index.adoc)** — end-user guide for vault
  navigation, private search, lossless editing, creation, renaming, backlink
  rewriting, attachment import, local graphs, and troubleshooting.
- **[Architecture (arc42)](docs/arc42/arc42-template.adoc)** — 12-section
  architecture documentation with C4 diagrams, ADRs, ISO/IEC 25010 quality
  requirements, technical risks, glossary, and appendices (detailed contracts,
  localization status, changelog, and agent contract).

## Status & Scope

Current maturity is **`0.1.0-alpha.6`** (incubation MVP). Cloud sync,
executable plugins, mobile clients, AI/semantic recall, packaging, and OS image
composition remain separate future products or acceptance gates.

## Contributing

Follow [AGENTS.md](AGENTS.md) and standard Git Flow (`feature/*` from
`develop`). Validate C++17 strict builds, offscreen Qt tests, and localization
(`python3 -B tools/check-i18n.py`) before submitting changes.

## License

First-party source and documentation are licensed under the MIT License; see
[LICENSE](LICENSE).
