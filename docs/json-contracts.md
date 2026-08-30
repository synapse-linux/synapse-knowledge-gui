# Process contracts

Every consumed schema major is exact. Extra keys and partially understood
packets are rejected.

## Synapse Knowledge

- `synapse.knowledge.notes/v1` supplies the bounded note inventory and source
  identities.
- `synapse.knowledge.search/v1` supplies ranked saved-vault results with
  authoritative source-ranged snippets.
- `synapse.knowledge.backlinks/v1` supplies source-ranged backlink occurrences.
- `synapse.knowledge.graph/v1` supplies a saved-source, depth-bounded local graph
  for delegation to Synapse Chart.

The client validates vault identity, relative note IDs, source hashes and sizes,
status values, aggregate counts and all nested values before updating a model.
For search it additionally requires the exact echoed query and requested limit,
sequential unique ranks, identities already present in `notes/v1`, snippets of at
most 320 UTF-8 bytes, exact snippet byte length and nested non-empty match ranges.
Search text is projected as plain Qt model data and never becomes rich text,
tooltip content or executable input.

## Synapse Doc

`synapse.doc.presentation/v1` must match the exact current Editor-approved raw
bytes by size and SHA-256. Frontmatter, block and inline-run shapes, UTF-8 ranges,
source payloads, ordering, coverage and warnings are validated before native Qt
formatting. Targets are not activated as anchors or rich-text tooltips.

## Synapse Editor

The client consumes `synapse.editor.document/v1`, `plan/v1`, `result/v1`,
`create/v1`, `rename/v1`, `backlink-rewrite-plan/v1`,
`backlink-rewrite/v1`, `attachment-import/v1` and `watch/v1`. Raw source bytes
remain authoritative. A mutation requires explicit user action and a verified
post-write receipt. Existing note writes additionally require an exact base hash.

For creation the client requires exactly `schema`, `noteId`, `sourceSha256`,
`sourceBytes`, `mode` and `created`. The echoed ID must equal the requested safe
non-hidden relative `.md` identity; hash and byte count must equal the private initial
content; `mode` must be decimal `384` (`0600`); and `created` must be true. A
typed conflict is not retried. Every other ambiguous post-write outcome fails
closed and triggers inventory reconciliation without assuming that no file was
published.

For rename the client requires exactly `schema`, `sourceNoteId`,
`destinationNoteId`, `sourceSha256`, `sourceBytes` and `renamed`. Both IDs must
match the direct request, be distinct safe non-hidden relative `.md` identities,
and the hash/size must match the clean loaded Editor bytes. `renamed` must be
true. A typed source/destination conflict is not retried. Any other post-write
failure or malformed receipt is ambiguous: editing is blocked and the Knowledge
inventory is rebuilt, preferring the destination when present and otherwise the
source. Namespace-only rename never requests backlink rewriting or submits
another note as part of that transaction.

The explicit rename-with-backlinks workflow captures the saved Knowledge
backlink set before rename. For every source it reopens exact Editor bytes,
requires their note-inventory hash/size, and invokes
`synapse.doc.link-rewrite-plan/v1`/`link-rewrite/v1`. The client validates every
full-link and target range, kind, preimage, result hash and aggregate bound before
creating an Editor plan. Wikilinks use the unambiguous vault-root destination
stem; Markdown links use a deterministic path relative to the source note's
post-rename identity.

After the namespace rename succeeds, the exact aggregate plan is first invoked
without `--write`. The preview and write receipts must match the same plan
SHA-256, source/destination IDs, canonical file ordering, per-file base/result
hashes and replacement counts. Only then is one `--write` sent. A typed conflict
means no backlink file changed. Any other malformed or failed post-write result
is ambiguous and is never retried; the saved-vault index is refreshed. The
rename remains a separate completed transaction even when backlink planning or
publication fails.

For attachment import the client requires exactly `schema`, `attachmentId`,
`sourceSha256`, `sourceBytes`, `mode`, `collision`, `imported` and
`deduplicated`. The ID must equal the requested safe non-hidden relative path and
must not end in `.md`. Hash and size must match the private bounded copy of the
selected local source; mode must be decimal `384`; collision must equal the
explicit request. A write result must report exactly one of `imported` or
`deduplicated` as true, except that `fail` permits only `imported=true`.

Before a write, an exact dry-run packet is mandatory. A typed collision is never
retried. An ambiguous post-write result may invoke only a dry-run with the
`deduplicate` policy against the same private source copy. Exact
`deduplicated=true` proves presence but does not retroactively validate the
failed write receipt. The GUI removes its private source copy and never invokes a
second write, opens a network source, writes the vault destination, or edits a
Markdown reference.

## Synapse Chart

The client accepts only `synapse.chart.view/v1` for a knowledge graph with the
expected view, bounded artifact identity and `opened=true`. Artifact paths are
not returned to the GUI contract.

Provider override paths and test-only screenshot/timeout options are CLI host
configuration, never values obtained from a contract, translation or widget.
