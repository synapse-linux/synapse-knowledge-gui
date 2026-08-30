# Changelog

## 0.1.0-alpha.6 - Unreleased

- Add an explicit Rename and Rewrite Backlinks action while preserving the
  namespace-only F2 rename path.
- Reopen every saved backlink source, validate its Knowledge identity, delegate
  semantic target ranges to Synapse Doc and construct one canonical Editor CAS
  transaction.
- Preview the exact transaction before one write, accept only source/result
  hashes bound to the same plan, and never retry a conflict or ambiguous result.
- Preserve labels, headings, blocks, Markdown titles and relative paths while
  refreshing the saved-vault index after the separate rename/rewrite sequence.

## 0.1.0-alpha.5

- Re-license the first-party Qt client and localization tooling under the MIT License.
- Add explicit local attachment import backed only by
  `synapse.editor.attachment-import/v1`.
- Stage the selected binary source in a private bounded snapshot, bind preview
  and write to its exact SHA-256, and validate destination, mode and collision
  policy before accepting success.
- Keep Qt out of vault publication, remote acquisition and Markdown link
  insertion.
- Never retry an ambiguous write; use only exact-byte dry-run reconciliation and
  remove the private source snapshot after every outcome.

## 0.1.0-alpha.4

- Add an explicit F2 Rename Note action backed only by
  `synapse.editor.rename/v1` and the clean current source hash.
- Validate both relative IDs, exact source hash/size and `renamed=true` before
  refreshing Knowledge and navigating to the destination.
- Preserve the source session on typed conflicts; never retry ambiguous writes
  and reconcile destination/source inventory while editing remains blocked.
- Keep backlink rewriting explicitly outside this atomic namespace-only gate.

## 0.1.0-alpha.3

- Add an explicit New Note action backed only by
  `synapse.editor.create/v1` and private initial-content temporaries.
- Validate non-hidden relative `.md` identity, exact initial hash/size, private mode and
  exclusive publication before refreshing Knowledge and opening the new note.
- Keep existing paths untouched on typed create conflicts and never retry an
  ambiguous post-write result.
- Reconcile the disposable inventory after malformed or otherwise uncertain
  create receipts without granting Qt write authority.
- Preserve saved-vault search, lossless edit, semantic preview and graph
  delegation after creation.

## 0.1.0-alpha.2

- Consume exact `synapse.knowledge.search/v1` results from the separate C17
  provider after a bounded 300 ms desktop debounce.
- Validate vault identity, query echo, source identity, result ordering, limits
  and exact UTF-8 snippet/match ranges before updating the Qt model.
- Replace the former in-memory title filter with ranked saved-vault full-text
  results while retaining note navigation and unsaved-edit confirmation.
- Fail closed on stale, malformed, duplicate or unknown-major search packets.

## 0.1.0-alpha.1

- Extract the Qt 6 desktop client from the authoritative C17 Synapse Knowledge
  repository into an independently buildable and removable project.
- Preserve the lossless Editor-owned source workflow, source-ranged Synapse Doc
  preview, bounded backlinks and Synapse Chart graph delegation.
- Preserve exact 64-locale catalog loading with complete `en_US` fallback and
  explicitly unfinished development catalogs for the other pinned locales.
- Keep all provider integrations on bounded direct-argv exact-major JSON
  contracts without a private shared ABI.
