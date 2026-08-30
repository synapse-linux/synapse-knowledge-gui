# Synapse Knowledge GUI

`Synapse Knowledge GUI` is the optional Qt 6 desktop client for the independent
Synapse knowledge tools. It is a presentation process, not a Markdown, vault,
index, graph or write authority.

The authoritative providers remain separate executables:

- `synapse-knowledge`: C17 vault inventory, private contentless full-text search,
  note metadata, backlinks and graph projection;
- `synapse-doc`: Markdown presentation contracts;
- `synapse-editor`: lossless preview, history, exclusive create/rename,
  attachment import, multi-file backlink transactions, watch and explicit
  atomic writes;
- `synapse-chart`: validated graph layout and interactive rendering.

The GUI invokes those providers with bounded direct argument arrays and accepts
only their exact-major JSON contracts. It can be removed without affecting any
CLI, SSH workflow, vault or derived index.

## Build

```sh
make
make test \
  KNOWLEDGE_BINARY=/path/to/synapse-knowledge \
  EDITOR_BINARY=/path/to/synapse-editor \
  DOC_BINARY=/path/to/synapse-doc \
  CHART_BINARY=/path/to/synapse-chart
```

Requirements are Qt 6 Core, Gui, Widgets and the Qt build tools. Qt Test is
required only for tests.

## Run

```sh
./build/synapse-knowledge-gui --vault /absolute/path/to/vault
```

Provider override options exist only for isolated development and qualification.
Production discovery uses the installed sibling executable or `/usr/bin`.

## Security boundary

- Vault-relative IDs remain opaque presentation identities.
- Provider output, search queries, source text and translations never become
  executable input.
- The client never parses Markdown or writes a note directly.
- New-note bytes are staged only in a private temporary and published exclusively
  by `synapse.editor.create/v1`; existing paths are never replaced.
- Namespace-only rename delegates a clean current note to
  `synapse.editor.rename/v1` with its exact base hash and never replaces a
  destination.
- The separate “Rename and rewrite backlinks” action first validates every
  Knowledge backlink occurrence through Synapse Doc, then renames the note, dry
  runs the exact Editor transaction and performs one all-or-nothing
  `synapse.editor.backlink-rewrite/v1` write. A conflict changes no backlink
  file; an ambiguous write is never retried and is reconciled through the
  authoritative index.
- Ambiguous rename results are never retried; the derived inventory is refreshed
  and editing remains blocked until authoritative state is reloaded.
- Local attachments are copied to a bounded private source snapshot and imported
  only through `synapse.editor.attachment-import/v1` with an exact SHA-256 and
  explicit fail/deduplicate policy. Qt never writes the vault destination.
- Attachment import neither downloads remote content nor inserts or rewrites a
  Markdown link. Ambiguous writes are reconciled read-only and never retried.
- All provider processes have bounded output, timeouts and whole-group teardown.
- Full-text results are exact-major packets with source-hash-bound snippet ranges;
  the GUI neither opens SQLite nor implements a second search engine.
- Preview uses native Qt text formatting without document HTML or remote media.
- Graph input and preview snapshots are private temporary files removed after use.

Only `en_US` is production-complete in this incubation branch. The other 63
pinned locale catalogs are explicit development fallbacks pending human review.

The scoped Knowledge MVP includes saved-vault inventory/search, lossless source
editing, semantic preview, graph delegation, exclusive create/rename, local
attachment import and explicit multi-file backlink rewrite. Cloud sync,
executable plugins, mobile clients and semantic/AI recall remain separate future
products or gates.

Packaging and Synapse OS composition are separate acceptance gates.
