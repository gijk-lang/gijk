#!/usr/bin/env python3
"""Writes the letter tables of runtime/gijk_rt.h from the Unicode data that comes with Python. Usage: unicode_tables.py [--check]"""
import pathlib, sys, unicodedata

HEADER = pathlib.Path(__file__).resolve().parent.parent / "runtime" / "gijk_rt.h"
BEGIN, END = "// ---- Letter tables, made by tools/unicode_tables.py ----\n", "// ---- End of the letter tables ----\n"
ALL = [c for c in range(0x80, 0x110000) if not 0xD800 <= c <= 0xDFFF]

def rows(change):
    """Rows of first, last, step and distance for all characters that become one other character."""
    out = []
    for c in ALL:
        new = change(chr(c))
        if len(new) != 1 or ord(new) == c: continue
        far = ord(new) - c
        if out:
            first, last, step, distance = out[-1]
            if distance == far and (c - last == step or (first == last and c - last <= 2)):
                out[-1] = (first, c, c - last, far)
                continue
        out.append((c, c, 1, far))
    return out

def ranges(test):
    out = []
    for c in ALL:
        if not test(chr(c)): continue
        if out and out[-1][1] == c - 1: out[-1][1] = c
        else: out.append([c, c])
    return out

def table(kind, name, items):
    lines, line = [], "   "
    for item in items:
        text = " {" + ", ".join(f"0x{x:X}" if x >= 0x80 else str(x) for x in item) + "},"
        if len(line) + len(text) > 120: lines, line = lines + [line], "   "
        line += text
    return f"[[maybe_unused]] static const {kind} {name}[] = {{\n" + "\n".join(lines + [line]) + "\n};\n"

def tables():
    # What Python does with a sigma shows which characters are letters with a case, and which ones it looks through.
    before = lambda c: (c + "\u03a3").lower()[-1] == "\u03c2"
    through = lambda c: ("A" + c + "\u03a3").lower()[-1] == "\u03c2" and not before(c)
    more = [(c, *(map(ord, chr(c).upper().ljust(3, "\0")))) for c in ALL if len(chr(c).upper()) > 1]
    return (f"// Unicode {unicodedata.unidata_version}. Characters below 0x80 are not here.\n"
            "typedef struct GijkLetters {\n    uint32_t first, last;\n    int32_t step, distance;\n} GijkLetters;\n"
            + table("GijkLetters", "gijk_upper_letters", rows(str.upper)) + table("GijkLetters", "gijk_lower_letters", rows(str.lower))
            + "// One character that becomes two or three.\n" + table("uint32_t", "gijk_upper_more", more).replace("gijk_upper_more[]", "gijk_upper_more[][4]")
            + "// Characters with an upper or a lower form, and characters that do not end a word.\n"
            + table("uint32_t", "gijk_cased", ranges(before)).replace("[]", "[][2]") + table("uint32_t", "gijk_looked_through", ranges(through)).replace("[]", "[][2]"))

def main():
    text = HEADER.read_text(encoding="utf-8")
    start, end = text.index(BEGIN) + len(BEGIN), text.index(END)
    new = text[:start] + tables() + text[end:]
    if "--check" in sys.argv: sys.exit(new != text and "the letter tables are not those of this Python's Unicode data")
    HEADER.write_text(new, encoding="utf-8")

if __name__ == "__main__": main()
