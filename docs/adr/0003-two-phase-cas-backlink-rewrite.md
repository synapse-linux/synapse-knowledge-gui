<!-- SPDX-License-Identifier: MIT -->
# ADR-0003: Two-Phase Dry-Run Preview and Non-Retrying CAS Backlink Rewrite

- **Status:** Accepted
- **Date:** 2026-08-30

## Context

Renaming a Markdown note can break incoming wikilinks, embeds, Markdown links,
and image links across other vault notes. However, `synapse-knowledge-gui` has
no Markdown parser and must never guess byte spans or silently rewrite files
under a simple `F2` rename. Furthermore, external edits can race between
planning, namespace renaming, and multi-file backlink updates, and a crashed or
malformed post-write process receipt leaves the on-disk state ambiguous.

## Decision

1. Keep namespace-only rename (`F2`, `synapse.editor.rename/v1`) strictly
   separate from **Rename and rewrite backlinks**
   (`renameNoteAndBacklinks()`), which is enabled only when the current note is
   clean, non-conflicted, and has 1 to 4,096 saved backlinks across at most
   1,024 files (aggregate ≤ 64 MiB).
2. Before mutating any file, freeze the saved Knowledge backlink inventory,
   reopen every referencing file through `synapse-editor inspect` verifying its
   SHA-256 and byte count match `notes/v1`, and delegate semantic link
   validation and exact target byte-range computation to
   `synapse-doc rewrite-links` (`synapse.doc.link-rewrite-plan/v1` →
   `synapse.doc.link-rewrite/v1`). The GUI computes only deterministic target
   spellings (vault-root stem for wikilinks/embeds; relative path for
   Markdown/image links) and verifies every preimage and post-edit SHA-256.
3. Execute two distinct, explicit transactions:
   - **Transaction 1 (Namespace Rename):** `synapse-editor rename --base-sha256
     --write`. Any pre-rename planning error or rename conflict aborts with
     zero vault mutations.
   - **Transaction 2 (All-or-Nothing CAS Backlink Rewrite):** Build one
     canonical `synapse.editor.backlink-rewrite-plan/v1` (lexicographically
     ordered `effectiveId`, hashed as `planSha256`). Run a mandatory dry-run
     `synapse-editor rewrite-backlinks --plan` and verify exact `planSha256`,
     file order, per-file base/result hashes, and replacement counts before
     sending **one** `--write` invocation (120 s timeout).
4. **Never retry** a conflict (exit code 3) or an ambiguous/malformed/timed-out
   write receipt. On a Transaction 2 conflict, Transaction 1 remains completed
   and zero backlink files change. On any post-write outcome, remove the
   temporary plan file and reconcile visible state read-only through
   `synapse-knowledge index` and `notes/v1`.

## Consequences

- **Positive:** Markdown syntax parsing remains exclusively in `synapse-doc` and
  multi-file atomic swap/rollback remains exclusively in `synapse-editor`.
  Ambiguous writes cannot cause duplicate mutations or silent corruption.
- **Negative / Trade-offs:** Because namespace rename and backlink rewrite are
  two separate transactions, a concurrent external modification to a backlink
  source between Transaction 1 and Transaction 2 leaves the note renamed while
  leaving backlink files untouched until the user resolves the conflict.
