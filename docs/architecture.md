# Architecture

```text
synapse-knowledge ── notes / search / backlinks / graph ─┐
synapse-doc ─────── source-ranged presentation ├─► Synapse Knowledge GUI
synapse-editor ───── document / plan / watch ───┤          │
synapse-chart ────── validated view receipt ────┘          ▼
                                                   native Qt 6 widgets
```

This repository owns only the unprivileged desktop client. It has no link-time
relationship with a private provider library and contains no Markdown parser,
SQLite index, graph layout engine or file publication implementation.

Each provider is selected by host code and executed using a direct `QProcess`
argument array in a dedicated process session under `C.UTF-8`. Output and error
streams, wall time and JSON depth are bounded. Completion, failure, timeout and
object destruction terminate the complete provider process group.

The client retains exact Editor-approved UTF-8 bytes separately from their Qt
UTF-16 display projection. Every write is an explicit Synapse Editor plan bound
to the original SHA-256. Preview is delegated to Synapse Doc from a private
snapshot. Graph layout and viewing are delegated to Synapse Chart from a private
bounded packet. Derived temporary files are removed after every result.

Saved-vault search is debounced in the client and delegated as a literal query
argument to Synapse Knowledge. The client validates the echoed query, vault
identity, counts, result ranks, note source identities and UTF-8 snippet/match
ranges. It renders snippets only as plain model text; it never opens a search
cache, executes FTS syntax or treats snippet content as rich text.

Machine contracts use relative note IDs and never disclose the vault root.
Unknown schema majors, fields, enums, ranges, hashes or aggregate counts fail
closed. Qt receives only validated presentation models and never evaluates
Markdown, document HTML, JavaScript, remote resources or translated executable
values.

The 64-locale catalog and native widget layout are presentation concerns owned by
this project. The providers remain locale-neutral or deterministic CLI tools and
must continue to work without Qt, a compositor or this client.
