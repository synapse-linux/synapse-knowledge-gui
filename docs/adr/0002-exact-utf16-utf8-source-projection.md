<!-- SPDX-License-Identifier: MIT -->
# ADR-0002: Exact UTF-16 ↔ UTF-8 Source Byte-Range Projection for Lossless Editing

- **Status:** Accepted
- **Date:** 2026-08-29

## Context

`synapse-editor` operates on authoritative raw UTF-8 note bytes (up to 16 MiB)
using exact UTF-8 byte offsets (`startByte`, `endByte`) and SHA-256 digests,
while preserving leading UTF-8 BOMs and original line endings (`\r\n` vs `\n`).
Conversely, Qt's `QPlainTextEdit` stores and exposes text in UTF-16 code units
with `\n`-normalized line breaks.

Re-encoding the entire widget buffer on save would silently strip UTF-8 BOMs,
normalize mixed or CRLF line endings outside edited regions, or risk splitting
surrogate pairs / multibyte UTF-8 sequences when translating edits into
`synapse.editor.plan/v1` operations.

## Decision

1. Retain the exact Editor-approved raw UTF-8 byte buffer (`baseRaw_` and
   `currentRaw_`) separately from the Qt UTF-16 display string (`displayText_`)
   in `KnowledgeSession`.
2. Project raw UTF-8 bytes into UTF-16 display text via `projectEditorSource()`
   (`gui/source_projection.cpp`), recording a per-UTF-16-index table
   (`rawBoundaries`) mapping each valid scalar boundary to its exact raw UTF-8
   byte offset (skipping any 3-byte UTF-8 BOM at offset 0 and tracking dominant
   `\r\n` vs `\n` line-ending style while marking interior surrogate halves
   `-1`).
3. Translate widget edits (after a 90 ms debounce) into minimal single-range
   `replace` operations via `buildEditorReplacement()`, computing the longest
   common UTF-16 prefix and suffix aligned strictly to valid UTF-16 surrogate
   boundaries and mapped UTF-8 scalar boundaries, re-applying the dominant
   newline convention only to newly inserted text.
4. Submit the cumulative `synapse.editor.plan/v1` (capped at 4,096 operations
   and 8 MiB) bound to `baseSha256` to `synapse-editor apply` for both dry-run
   preview/history (`undo`/`redo`) and explicit `--write` publication, rejecting
   edits that contain NUL bytes, unpaired surrogates, or exceed 16 MiB.

## Consequences

- **Positive:** Unedited regions — including leading UTF-8 BOMs, CRLF endings,
  and non-ASCII multibyte scalars — remain bit-for-bit identical across edits,
  undo/redo, and atomic saves (verified by randomized property tests in
  `tests/test_gui_session.cpp`).
- **Negative / Trade-offs:** Each staged edit appends to the session operation
  array and invokes `synapse-editor apply` to obtain the authoritative result
  buffer and undo/redo depths, capping an unsaved editing session at 4,096
  operations or an 8 MiB plan file until saved or reloaded.
