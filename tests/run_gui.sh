#!/usr/bin/env bash
set -euo pipefail

gui=${1:?GUI binary required}
knowledge=${2:?Knowledge provider required}
editor=${3:?Editor provider required}
doc=${4:?Doc provider required}
chart=${5:?Chart provider required}
project=$(cd "$(dirname "$0")/.." && pwd)
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
chmod 0700 "$root"
cp -a "$project/tests/fixtures/vault" "$root/vault"
chmod 0700 "$root/vault"
mkdir -m 0700 "$root/cache"

export QT_QPA_PLATFORM=offscreen
export SYNAPSE_KNOWLEDGE_DOC=$doc
export SYNAPSE_KNOWLEDGE_CACHE_HOME=$root/cache

LC_ALL=C.UTF-8 "$gui" --help >"$root/help-c"
LC_ALL=it_IT.UTF-8 "$gui" --help >"$root/help-it"
LC_ALL=ar_EG.UTF-8 "$gui" --help >"$root/help-ar"
cmp "$root/help-c" "$root/help-it"
cmp "$root/help-c" "$root/help-ar"
[[ $(LC_ALL=ar_EG.UTF-8 "$gui" --version) == 'synapse-knowledge-gui 0.1.0-alpha.6' ]]

before=$(find "$root/vault" -type f -name '*.md' -print0 | sort -z \
  | xargs -0 sha256sum | sha256sum | cut -d' ' -f1)
for locale in en_US ar unknown_LOCALE; do
  "$gui" --vault "$root/vault" --note Home.md \
    --knowledge-provider "$knowledge" --editor-provider "$editor" \
    --doc-provider "$doc" --chart-provider "$chart" \
    --locale "$locale" --test-ready-timeout 15000 \
    --test-screenshot "$root/$locale.png"
  python - "$root/$locale.png" <<'PY'
import pathlib,sys
payload=pathlib.Path(sys.argv[1]).read_bytes()
assert payload.startswith(b'\x89PNG\r\n\x1a\n') and len(payload)>1024
PY
done
LC_ALL=it_IT.UTF-8 "$gui" --vault "$root/vault" --note Home.md \
  --knowledge-provider "$knowledge" --editor-provider "$editor" \
  --doc-provider "$doc" --chart-provider "$chart" \
  --test-ready-timeout 15000 >/dev/null
"$gui" --vault "$root/vault" --note Home.md \
  --knowledge-provider "$knowledge" --editor-provider "$editor" \
  --doc-provider "$doc" --chart-provider "$chart" --locale en_US \
  --test-search Architecture --test-ready-timeout 15000 \
  --test-screenshot "$root/search.png"
python - "$root/search.png" <<'PY'
import pathlib,sys
payload=pathlib.Path(sys.argv[1]).read_bytes()
assert payload.startswith(b'\x89PNG\r\n\x1a\n') and len(payload)>1024
PY
if "$gui" --vault "$root/vault" --knowledge-provider "$knowledge" \
     --editor-provider "$editor" --doc-provider "$doc" --chart-provider "$chart" \
     --test-search Architecture >/dev/null 2>&1; then
  echo 'accepted test search without bounded test lifecycle' >&2; exit 1
fi

after=$(find "$root/vault" -type f -name '*.md' -print0 | sort -z \
  | xargs -0 sha256sum | sha256sum | cut -d' ' -f1)
[[ $before == "$after" ]]
[[ $(grep -cve '^$' "$project/gui/i18n/locales.txt") == 64 ]]

# Timeout teardown kills the complete direct-argv process group, not only the
# immediate provider while leaving a grandchild behind.
cat >"$root/slow-provider" <<'SH'
#!/bin/sh
sleep 30 &
printf '%s\n' "$!" >"$SYNAPSE_SLOW_PID"
wait
SH
chmod 0700 "$root/slow-provider"
export SYNAPSE_SLOW_PID=$root/slow.pid
set +e
"$gui" --vault "$root/vault" --knowledge-provider "$root/slow-provider" \
  --editor-provider "$editor" --doc-provider "$doc" --chart-provider "$chart" \
  --test-ready-timeout 500 >/dev/null 2>&1
status=$?
set -e
[[ $status == 4 ]]
for attempt in 1 2 3 4 5 6 7 8 9 10; do
  [[ -s $SYNAPSE_SLOW_PID ]] || { sleep 0.05; continue; }
  child=$(cat "$SYNAPSE_SLOW_PID")
  kill -0 "$child" 2>/dev/null || break
  sleep 0.05
done
if [[ -s $SYNAPSE_SLOW_PID ]] && kill -0 "$(cat "$SYNAPSE_SLOW_PID")" 2>/dev/null; then
  echo 'timed-out provider grandchild survived' >&2; exit 1
fi

echo 'synapse-knowledge GUI smoke tests: PASS'
