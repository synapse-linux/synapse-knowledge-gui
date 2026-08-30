# Architecture

```text
synapse-knowledge ── notes / search / backlinks / graph ─┐
synapse-doc ─ presentation / typed link rewrite plan ├─► Synapse Knowledge GUI
synapse-editor ─ document / create / rename / backlink transaction / attachment / watch ┤  │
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

New-note interaction supplies only a non-hidden relative `.md` identity and bounded initial
UTF-8 bytes. The client writes those bytes to its private temporary directory and
passes that path to Synapse Editor with explicit `--write`. Only an exact
`create/v1` receipt matching the requested identity, byte count, SHA-256, private
mode and `created=true` can trigger index refresh and navigation. A malformed or
ambiguous post-write response is never retried; the disposable inventory is
reconciled while the result remains failed.

Rename is available only for a clean, non-conflicted current note. The client
passes source ID, distinct non-hidden destination ID and the exact loaded base
SHA-256 directly to Synapse Editor. Only a `rename/v1` receipt bound to both IDs,
the current bytes and `renamed=true` is accepted. Success refreshes Knowledge and
opens the destination. Typed conflicts keep the source session; every ambiguous
post-write result blocks editing and reconciles destination first, then source,
without retrying. No backlink note is submitted to Editor, so this
namespace-only gate cannot rewrite incoming links.

The separate rename-with-backlinks action freezes the saved backlink inventory
before namespace mutation. Each source is reopened through Editor and its hash is
matched to the Knowledge inventory. Doc then revalidates the full link ranges and
semantic fields using its own parser and returns only exact target preimages and
replacement bytes. The GUI computes deterministic post-rename target spelling
but never parses Markdown.

Only after every file has a bounded result hash does the client rename the note.
It then submits one canonical Editor plan, validates a no-write preview and sends
one write request. Editor owns all multi-file exchanges and rollback. A typed
conflict leaves every backlink file unchanged even though the prior namespace
rename remains valid. Ambiguous post-write outcomes are not retried; index
reconciliation determines visible saved state.

Attachment import is independent from the active Markdown note. The client reads
an explicitly selected local regular file into a private mode-`0600` bounded
snapshot while calculating its SHA-256. It passes only that stable snapshot, a
safe non-hidden non-`.md` destination and an explicit collision policy to
Synapse Editor. A dry-run receipt is validated before the single write request.
Success requires an exact `attachment-import/v1` receipt bound to destination,
hash, size, mode and policy. The private snapshot is always removed.

A typed collision is not retried. A malformed, timed-out or failed post-write
result triggers only a dry-run `deduplicate` reconciliation against the same
private bytes. Reconciliation may prove that the exact attachment is present,
but the original operation remains failed because its write receipt was not
valid. No second write is requested. Knowledge indexes are not refreshed because
attachments are not Markdown authority. The GUI performs no remote acquisition
and no implicit link insertion.

Machine contracts use relative note IDs and never disclose the vault root.
Unknown schema majors, fields, enums, ranges, hashes or aggregate counts fail
closed. Qt receives only validated presentation models and never evaluates
Markdown, document HTML, JavaScript, remote resources or translated executable
values.

The 64-locale catalog and native widget layout are presentation concerns owned by
this project. The providers remain locale-neutral or deterministic CLI tools and
must continue to work without Qt, a compositor or this client.
