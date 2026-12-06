"""Minimal gettext .po -> .mo compiler (standalone, no dependencies).

Used as a fallback when the gettext tools are unavailable. Accepts the same
invocation form as msgfmt for the subset needed here:

    po_to_mo.py --check -o OUTPUT INPUT
    po_to_mo.py INPUT OUTPUT

Contexts and plural forms are not supported; msgstr[0] is used and entries
marked fuzzy are skipped.
"""

import struct
import sys


def unquote(text):
    return text[1:-1].encode("utf-8").decode("unicode_escape").encode("latin-1")


def parse_po(path):
    entries = []
    entry = None
    last = None
    fuzzy = False

    def flush():
        if entry is not None and not fuzzy:
            entries.append((entry["msgid"], entry["msgstr"]))

    with open(path, "r", encoding="utf-8") as handle:
        for raw in handle:
            line = raw.strip()
            if not line:
                flush()
                entry, last, fuzzy = None, None, False
                continue
            if line.startswith("#,"):
                if "fuzzy" in line:
                    fuzzy = True
                continue
            if line.startswith("#"):
                continue
            if line.startswith("msgid_plural"):
                last = None
                continue
            if line.startswith("msgid "):
                flush()
                entry = {"msgid": unquote(line[len("msgid "):]), "msgstr": b""}
                last = "msgid"
                continue
            if line.startswith("msgstr"):
                if entry is not None:
                    entry["msgstr"] = unquote(line.split(" ", 1)[1]) if " " in line else b""
                last = "msgstr"
                continue
            if line.startswith('"'):
                if entry is not None and last == "msgid":
                    entry["msgid"] += unquote(line)
                elif entry is not None and last == "msgstr":
                    entry["msgstr"] += unquote(line)
                continue
        flush()
    return dict(entries)


def build_mo(catalog):
    items = sorted(catalog.items())
    count = len(items)
    ids = b""
    strings = b""
    id_offsets = []
    string_offsets = []
    for key, value in items:
        id_offsets.append((len(ids), len(key)))
        ids += key + b"\x00"
        string_offsets.append((len(strings), len(value)))
        strings += value + b"\x00"

    ids_start = 7 * 4 + 16 * count
    strings_start = ids_start + len(ids)

    output = [struct.pack("<7I", 0x950412DE, 0, count, 7 * 4, 7 * 4 + 8 * count, 0, 0)]
    for offset, length in id_offsets:
        output.append(struct.pack("<2I", length, ids_start + offset))
    for offset, length in string_offsets:
        output.append(struct.pack("<2I", length, strings_start + offset))
    output.append(ids)
    output.append(strings)
    return b"".join(output)


def main(argv):
    output = None
    inputs = []
    index = 0
    while index < len(argv):
        argument = argv[index]
        if argument in ("--check", "-c", "--verbose"):
            index += 1
        elif argument == "-o":
            output = argv[index + 1]
            index += 2
        elif argument.startswith("-"):
            index += 1
        else:
            inputs.append(argument)
            index += 1
    if output is None or len(inputs) != 1:
        print(__doc__)
        return 2

    catalog = parse_po(inputs[0])
    with open(output, "wb") as handle:
        handle.write(build_mo(catalog))
    print("compiled %d messages -> %s" % (len(catalog), output))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
