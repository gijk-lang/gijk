#!/usr/bin/env python3
"""Takes the parser out of darkhttpd.c and puts the Gijk one in its place.

  use_gijk.py darkhttpd.c new.c     writes new.c
  use_gijk.py lines files           counts lines of code, without comments and empty lines
"""
import pathlib, re, sys

GONE = ["make_safe_url", "urldecode", "normalize_path", "parse_field", "parse_range_field", "parse_request"]

def code_lines(text):
    return sum(1 for line in re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S).split("\n") if line.strip())

if sys.argv[1] == "lines":
    for path in map(pathlib.Path, sys.argv[2:]): print(f"  {path.name}: {code_lines(path.read_text(encoding='utf-8'))}")
    sys.exit(0)

source = open(sys.argv[1], encoding="utf-8").read()
taken = 0
for name in GONE:
    # The comment above, the head, and everything up to the first "}" at the start of a line.
    found = list(re.finditer(r"(?:^/\*(?:(?!\*/).)*\*/\n)?^static [^\n;]*\b" + name + r"\([^;{]*\) \{\n.*?^\}\n", source, re.M | re.S))
    if len(found) != 1: sys.exit(f"{name} was found {len(found)} times")
    taken += code_lines(found[0][0])
    source = source[:found[0].start()] + source[found[0].end():]
place = "/* Returns Connection or Keep-Alive header"
if source.count(place) != 1 or "strntoupper(" not in source[:source.index(place)]: sys.exit("the place for the new parser was not found")
open(sys.argv[2], "w", encoding="utf-8").write(source.replace(place, '#include "glue.h"\n\n' + place))
print(f"{taken} lines of C code taken out")
