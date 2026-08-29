#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Validate stable GUI translation IDs, placeholders and pinned locale shape."""

import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    catalog = root / "gui/i18n/synapse-knowledge_en_US.ts"
    messages = ET.parse(catalog).getroot().findall("./context/message")
    identifiers = {message.get("id") for message in messages}
    if None in identifiers or len(identifiers) != len(messages):
        raise SystemExit("catalog IDs are missing or duplicated")

    used: set[str] = set()
    literal = re.compile(r'"(synapse\.knowledge\.[^"\\]+)"')
    for path in sorted((root / "gui").glob("*.cpp")):
        for value in literal.findall(path.read_text(encoding="utf-8")):
            if "/v" not in value:
                used.add(value)
    if used != identifiers:
        raise SystemExit(f"translation ID mismatch: missing={sorted(used-identifiers)} "
                         f"unused={sorted(identifiers-used)}")

    placeholder = re.compile(r"%[1-9][0-9]*")
    for message in messages:
        source = message.findtext("source", "")
        translation = message.findtext("translation", "")
        if placeholder.findall(source) != placeholder.findall(translation):
            raise SystemExit(f"placeholder mismatch: {message.get('id')}")
        if message.find("translation").get("type") == "unfinished":
            raise SystemExit(f"unfinished en_US message: {message.get('id')}")

    locales = [line.strip() for line in
               (root / "gui/i18n/locales.txt").read_text(encoding="utf-8").splitlines()
               if line.strip()]
    if len(locales) != 64 or len(set(locales)) != 64 or "en_US" not in locales:
        raise SystemExit("pinned locale manifest must contain 64 unique IDs")
    print(f"GUI i18n contract: PASS ({len(identifiers)} IDs, {len(locales)} locales)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
