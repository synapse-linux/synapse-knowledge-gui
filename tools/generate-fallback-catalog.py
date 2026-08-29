#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate a deterministic unfinished Qt TS catalog for en_US fallback."""

import argparse
import re
import xml.etree.ElementTree as ET
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--locale", required=True)
    parser.add_argument("--base", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    if not re.fullmatch(r"[A-Za-z]{2,3}(?:_[A-Za-z0-9]{2,8}|@[A-Za-z0-9]{2,16})?", args.locale):
        raise SystemExit("invalid locale identifier")

    base = ET.parse(args.base).getroot()
    output = ET.Element("TS", {"version": "2.1", "language": args.locale,
                                "sourcelanguage": "en_US"})
    for source_context in base.findall("context"):
        context = ET.SubElement(output, "context")
        ET.SubElement(context, "name").text = source_context.findtext("name", "")
        for source_message in source_context.findall("message"):
            identifier = source_message.get("id")
            if not identifier:
                raise SystemExit("base message lacks stable id")
            message = ET.SubElement(context, "message", {"id": identifier})
            ET.SubElement(message, "source").text = source_message.findtext("source", "")
            ET.SubElement(message, "translation", {"type": "unfinished"})

    ET.indent(output, space="  ")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    payload = ET.tostring(output, encoding="unicode", short_empty_elements=False)
    args.output.write_text('<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE TS>\n'
                           + payload + "\n", encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
