#!/usr/bin/env python3
"""Generate negative XML Info.plist bundles for the Wave 4 app-bundle tests.

Usage: gen-bundle-negatives.py <output-dir>

Creates BadXML.app (malformed XML), BadRoot.app (array root) and
MissingExec.app (dictionary without CFBundleExecutable) under output-dir.
"""
import os
import sys


def write_bundle(root, name, plist_text):
    info = os.path.join(root, name, "Contents", "Info.plist")
    os.makedirs(os.path.dirname(info), exist_ok=True)
    with open(info, "w", encoding="utf-8") as f:
        f.write(plist_text)


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: gen-bundle-negatives.py <output-dir>")
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    write_bundle(
        out,
        "BadXML.app",
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" '
        '"http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n'
        '<plist version="1.0">\n<dict>\n'
        "<key>CFBundleExecutable</key>\n<string>TestApp</string>\n",
    )
    write_bundle(
        out,
        "BadRoot.app",
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<plist version="1.0">\n<array>\n<string>x</string>\n</array>\n'
        "</plist>\n",
    )
    write_bundle(
        out,
        "MissingExec.app",
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<plist version="1.0">\n<dict>\n'
        "<key>CFBundleIdentifier</key>\n"
        "<string>dev.macbridge.noexec</string>\n</dict>\n</plist>\n",
    )


if __name__ == "__main__":
    main()
