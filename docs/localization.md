# GUI localization status

The GUI follows `synapse.i18n.policy/v1` and the workspace's pinned 64-locale
CachyOS release set. `gui/i18n/locales.txt` is the application snapshot of that
inventory. Build output contains one `.qm` catalog for every line and embeds the
same catalogs plus the manifest in `synapse-knowledge-gui`.

All user-visible application prose uses 77 stable `synapse.knowledge.*`
translation IDs, including attachment source, destination and collision-policy
prompts. User content, relative note IDs, paths, provider argv, JSON keys,
schemas, hashes and status enums are never translated.

## Current coverage

- `en_US`: complete source/fallback catalog.
- Other 63 pinned locale IDs: structurally present, load-tested, explicitly
  unfinished and served by per-message `en_US` fallback.
- Unknown, malformed or unavailable locale requests: deterministic `en_US`.
- Arabic and other RTL locales: host widget layout direction follows Qt locale
  metadata; source text direction remains handled by Qt's native text engine.

This is development-grade locale support, not production-complete translation.
A future release gate must supply reviewed translations, validate placeholder
parity, exercise accelerator keys, and visually review representative LTR and
RTL layouts before claiming complete localized coverage.

`tools/generate-fallback-catalog.py` deterministically derives unfinished
catalogs from the authoritative `en_US` stable-ID set. It does not translate text
or contact any external service.
