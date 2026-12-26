<!-- SPDX-License-Identifier: MIT -->
# ADR-0004: 64-Locale Embedded QRC Catalog Pipeline with Authoritative `en_US` Source

- **Status:** Accepted
- **Date:** 2026-08-29

## Context

Synapse workspace localization policy mandates that first-party CLIs emit
deterministic `en_US` (`C.UTF-8`) text while first-party GUIs support the exact
pinned 64-locale CachyOS release inventory with `en_US` fallback, stable typed
translation IDs, and RTL layout support. Machine contracts, relative note IDs,
paths, and provider arguments must never be translated, and unfinished
translations must never be misrepresented as production-reviewed prose.

## Decision

1. Pin the exact 64-locale inventory in `gui/i18n/locales.txt` and maintain
   `gui/i18n/synapse-knowledge_en_US.ts` as the single authoritative source
   catalog using stable `synapse.knowledge.*` message IDs (89 IDs at commit
   `7a29f53`, loaded via `qtTrId()`).
2. At build time (`Makefile`), compile `en_US` strictly with
   `lrelease6 -fail-on-unfinished -fail-on-invalid`, and deterministically
   generate the other 63 locale `.ts` catalogs via
   `tools/generate-fallback-catalog.py` with every translation marked
   `type="unfinished"` (no machine translation or network access), compiling
   them with `lrelease6 -fail-on-invalid`.
3. Embed `locales.txt` and all 64 `.qm` binaries into `synapse-knowledge-gui`
   via a reproducible Qt Resource Collection (`SOURCE_DATE_EPOCH`, `rcc`), and
   also install the `.qm` files under `/usr/share/synapse-knowledge-gui/i18n/`.
4. In `LocalizationManager` (`gui/localization.cpp`), always install the `en_US`
   `QTranslator` as the base fallback layer before installing any selected
   locale translator, normalize unknown/malformed locale requests to `en_US`,
   and mirror `KnowledgeWindow` layout direction when `QLocale::textDirection()`
   is `Qt::RightToLeft`. Keep CLI `--help` and `--version` deterministic
   `C.UTF-8` (`gui/main.cpp`).
5. Gate every test run with `python3 -B tools/check-i18n.py`, enforcing exact
   1-to-1 parity between C++ `synapse.knowledge.*` literals and `en_US` catalog
   IDs, `%N` placeholder parity, zero unfinished `en_US` entries, and 64 unique
   pinned locale IDs.

## Consequences

- **Positive:** The binary is self-contained with deterministic `en_US`
  fallback across all 64 pinned locales and verifiable RTL widget mirroring;
  missing or unused translation IDs fail CI immediately.
- **Negative / Trade-offs:** 63 of 64 catalogs are explicitly unfinished
  development fallbacks in `0.1.0-alpha.6`; production localized release
  requires future human-reviewed translations, accelerator verification, and
  visual LTR/RTL review.
