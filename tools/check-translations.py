#!/usr/bin/env python3
"""Check translations/*.ts: placeholders (%1, %n, {CALL}), HTML tags, links and line breaks must be the
same as in the English text, and plural entries must have all their forms. Exit code 1 on a problem."""
import collections
import glob
import os
import re
import sys
import xml.etree.ElementTree as ET

TOKEN = re.compile(r"%L?\d+|%n|\{[A-Z]+\}|</?(?:b|i|br|ol|li|a|span)\b[^>]*>|https?://[^\s\"<]+")


def tokens(text):
    return collections.Counter(TOKEN.findall(text))


def main():
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "translations")
    problems = 0
    for path in sorted(glob.glob(os.path.join(root, "*.ts"))):
        done = total = 0
        for msg in ET.parse(path).getroot().iter("message"):
            source = msg.findtext("source") or ""
            tr = msg.find("translation")
            if tr is None or tr.get("type") in ("vanished", "obsolete"):
                continue
            total += 1
            forms = [f.text or "" for f in tr.findall("numerusform")] if msg.get("numerus") == "yes" else [tr.text or ""]
            if not any(forms):
                continue  # not translated: English is shown
            done += 1
            for text in forms:
                lost, extra = tokens(source) - tokens(text), tokens(text) - tokens(source)
                if msg.get("numerus") == "yes":
                    lost.pop("%n", None)  # "one spot" may leave the number out
                if not text or lost or extra or source.count("\n") != text.count("\n"):
                    problems += 1
                    print(f"{os.path.basename(path)}: {source[:70]!r}: missing {dict(lost)}, not in English {dict(extra)}")
        print(f"{os.path.basename(path)}: {done} of {total} texts translated")
    print("OK" if not problems else f"{problems} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
