# Synapse Knowledge GUI agent contract

- This repository owns only the unprivileged Qt 6 desktop presentation client.
  The authoritative vault, index and search implementation remains the C17
  `synapse-knowledge` CLI and must work without this project, Qt or Wayland.
- Consume Synapse Knowledge, Doc, Editor and Chart only through bounded direct
  argv and exact-major JSON contracts. Do not link private provider ABIs, copy
  Markdown parsing, duplicate graph layout or write Markdown directly.
- Keep executable paths in host configuration. QML/widgets, translations and
  document content never construct provider argv, paths or identifiers.
- Treat vault-relative note IDs and provider content as untrusted. Validate exact
  keys, schema majors, bounds, UTF-8 ranges, hashes and aggregate counts before
  projection into Qt models.
- Every explicit write belongs to Synapse Editor. Preview and Markdown-semantic
  rewrite ranges belong to Synapse Doc; graph rendering belongs to Synapse
  Chart; indexing, resolution and search belong to Synapse Knowledge.
- Namespace rename and backlink rewrite are separate transactions. Preview the
  exact multi-file Editor plan before one write, never retry ambiguous outcomes,
  and refresh the authoritative saved-vault index after either result.
- Provider execution uses direct `QProcess` argument arrays under deterministic
  `C.UTF-8`, bounded stdout/stderr and timeouts, with whole-process-group teardown.
- Support the exact 64 pinned workspace locales with stable translation IDs,
  complete `en_US` fallback and honest unfinished development catalogs.
- Pass strict GCC/Clang C++17, ASan/UBSan, analyzer, hostile contract, offscreen
  GUI, localization, reproducibility, hardening and x86-64-baseline gates.
- Packaging belongs only in `synapse-pkgbuilds/synapse-knowledge-gui`; do not add
  a PKGBUILD or compose this client into Synapse OS before acceptance.
- Generated code, comments, documentation, reports and user-facing artifacts are
  written in English.
