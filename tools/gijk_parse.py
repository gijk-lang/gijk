#!/usr/bin/env python3
"""Reference parser for the Gijk SPEC v0.4.1 grammar. It answers one question: does this text parse?
Usage: gijk_parse.py file.gijk ...   |   gijk_parse.py --md plan.md  (checks every ```gijk block)"""
import re, sys

KEYWORDS = set("""fn struct enum contract let var region using view inout parallel comptime return if else
match for in while break continue try catch and or not extern import pub from with any
true false none""".split())
OPS = ["+%=", "-%=", "*%=", "<<=", ">>=", "->", "??", "..", "+%", "-%", "*%", "==", "!=", "<=", ">=", "+=", "-=",
       "*=", "/=", "%=", "&=", "|=", "^=", ".{", "<<", "+", "-", "*", "/", "%", "&", "|", "^", "~", "<", ">", "=",
       "?", "!", ".", ",", ":", ";", "(", ")", "[", "]", "{", "}", "@"]
ASSIGN = ("=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", "+%=", "-%=", "*%=")
CONT_END = {"+", "-", "*", "/", "%", "+%", "-%", "*%", "==", "!=", "<=", ">=", "&", "|", "^", "<<", "??", ",",
            "->", "and", "or", "not", "..", *ASSIGN}
GAP = re.compile(r"(?:[ \n]|//[^\n]*)*")

class Err(Exception): pass

class Tok:
    __slots__ = "k v line sp".split()          # kind, text, line, space before
    def __init__(s, k, v, line, sp=False): s.k, s.v, s.line, s.sp = k, v, line, sp
    def __repr__(s): return f"{s.k}:{s.v!r}@{s.line}"

def goes_on(out):
    """Does the last token carry its line on into the next one?"""
    if not out or out[-1].k not in ("op", "kw"): return False
    t = out[-1]
    if t.v in CONT_END: return True
    if t.v in "<>" and t.sp: return True                # a comparison; type arguments have no space
    return t.v == ">" and len(out) > 1 and out[-2].v == ">" and out[-2].sp      # a shift: a >> b

def comment_end(src, i, line):
    """The place after the block comment at i."""
    d = 0
    while True:
        if src.startswith("/*", i): d += 1; i += 2
        elif src.startswith("*/", i):
            d -= 1; i += 2
            if d == 0: return i
        elif i >= len(src): raise Err(f"line {line}: comment not closed")
        else: i += 1

def string_end(src, j, line):
    """The place after the text whose first quote is at j, and the {values} in it."""
    n, parts, j = len(src), [], j + 1
    while True:
        if j >= n or src[j] == "\n": raise Err(f"line {line}: string not closed")
        if src[j] == "\\": j += 1 + (src[j+1:j+2] != "\n")
        elif src.startswith("{{", j) or src.startswith("}}", j): j += 2
        elif src[j] == "{":
            d, k = 1, j + 1
            while d:
                if k >= n or src[k] == "\n" or src.startswith("//", k): raise Err(f"line {line}: {{ in string not closed")
                if src.startswith("/*", k): k = comment_end(src, k, line); continue
                if src.startswith('r"', k) and not re.match(r"\w", src[k-1], re.A): k = src.index('"', k + 2) + 1; continue
                if src[k] == '"': k = string_end(src, k, line)[0]; continue
                d += (src[k] == "{") - (src[k] == "}"); k += 1
            parts.append(src[j+1:k-1]); j = k
        elif src[j] == "}": raise Err(f"line {line}: write }}}} for a brace in a string")
        elif src[j] == '"': return j + 1, parts
        else: j += 1

def lex(src, line0=1):
    out, i, n, line = [], 0, len(src), line0
    stack = []            # open brackets: '(' '[' '{' and '.' for '.{' ; INDENT levels are kept apart
    style = None          # one file uses ":" blocks or "{" blocks
    indents = [0]
    bol, sp = True, False
    def last(): return out[-1] if out else None
    while i < n:
        if bol and not stack:
            j = i
            while j < n and src[j] == " ": j += 1
            if j < n and src[j] == "\t": raise Err(f"line {line}: tab in indentation")
            if j >= n: break
            if src[j] == "\n": i = j + 1; line += 1; continue
            if src.startswith("//", j):
                while j < n and src[j] != "\n": j += 1
                i = j; bol = True
                if i < n: i += 1; line += 1
                continue
            if src.startswith("/*", j):                    # a line of comments does not count
                k = j
                while src.startswith("/*", k):
                    k = comment_end(src, k, line)
                    while k < n and src[k] == " ": k += 1
                if k >= n or src[k] == "\n" or src.startswith("//", k):
                    line += src.count("\n", i, k); i = k
                    while i < n and src[i] != "\n": i += 1
                    if i < n: i += 1; line += 1
                    continue
            col = j - i; i = j; bol = False
            if src[i] == "." and src[i:i+2] != ".{" and last() and last().k == "NL":
                out.pop(); continue                    # next line starts with '.': the statement goes on
            if last() and last().k == "op" and last().v == ":" :
                raise Err(f"line {line}: ':' must end its line")
            if last() and last().k == "BLOCK":
                if col <= indents[-1]: raise Err(f"line {line}: expected an indented block")
                indents.append(col); out[-1] = Tok("op", "INDENT", line); continue
            while col < indents[-1]:
                indents.pop(); out.append(Tok("op", "DEDENT", line)); out.append(Tok("NL", "", line))
            if col != indents[-1]: raise Err(f"line {line}: indentation does not match")
            continue
        c = src[i]
        if c == "\n":
            line += 1; i += 1
            in_round = stack and stack[-1] in "([."
            if in_round: sp = True; continue
            l = last()
            if l and l.k == "op" and l.v == ":" and not stack:
                if style == "{": raise Err(f"line {line-1}: ':' block in a file of {{ }} blocks")
                style = ":"
                out[-1] = Tok("BLOCK", ":", line); bol = True; continue
            if l and l.k == "op" and l.v == ":": raise Err(f"line {line-1}: ':' block inside braces or brackets")
            if goes_on(out):
                sp = True
                while i < n and src[i] == " ": i += 1
                continue
            if stack:                                  # inside { }: newline ends a statement, '.' continues
                m = GAP.match(src, i)
                if src.startswith(".", m.end()) and not src.startswith(".{", m.end()) and l and l.k != "NL" and l.v != "{":
                    line += m[0].count("\n"); i = m.end(); sp = True; continue
            if l and l.k != "NL": out.append(Tok("NL", "", line))
            bol = not stack; sp = False; continue
        if c == " ": sp = True; i += 1; continue
        if src.startswith("//", i):
            while i < n and src[i] != "\n": i += 1
            continue
        if src.startswith("/*", i):
            j = comment_end(src, i, line); line += src.count("\n", i, j); i = j; sp = True
            continue
        if src.startswith('r"', i):
            j = src.index('"', i + 2); out.append(Tok("str", src[i:j+1], line, sp)); line += src.count("\n", i, j)
            i = j + 1; sp = False; continue
        if c == '"':
            j, parts = string_end(src, i, line)
            for p in parts:
                P(lex(p.strip(" "), line)).only_expr()
            out.append(Tok("str", src[i:j], line, sp)); i = j; sp = False; continue
        m = re.compile(r"0x[0-9a-fA-F_]+|0b[01_]+|\d[\d_]*(\.\d[\d_]*)?([eE][+-]?\d+)?", re.A).match(src, i)
        if m:
            if re.match(r"\w", src[m.end():m.end()+1]): raise Err(f"line {line}: a number runs into a name")
            out.append(Tok("num", m[0], line, sp)); i = m.end(); sp = False; continue
        m = re.compile(r"[A-Za-z_]\w*", re.A).match(src, i)
        if m:
            w = m[0]; out.append(Tok("kw" if w in KEYWORDS else "id", w, line, sp)); i = m.end(); sp = False
            continue
        for o in OPS:
            if src.startswith(o, i):
                if o == "{" and not stack and not (last() and last().v in ("catch", "|")):
                    if style == ":": raise Err(f"line {line}: {{ }} block in a file of ':' blocks")
                    style = "{"
                if o in ("(", "[", "{", ".{"): stack.append(o[0])
                if o in (")", "]", "}"):
                    want = {")": "(", "]": "[", "}": "{."}[o]
                    if not stack or stack.pop() not in want: raise Err(f"line {line}: unmatched {o}")
                out.append(Tok("op", o, line, sp)); i += len(o); sp = False; break
        else: raise Err(f"line {line}: unexpected {c!r}")
    if stack: raise Err(f"bracket {stack[-1]} not closed")
    if out and out[-1].k == "BLOCK": raise Err("block has no body")
    if out and out[-1].k != "NL": out.append(Tok("NL", "", line))
    while len(indents) > 1: indents.pop(); out += [Tok("op", "DEDENT", line), Tok("NL", "", line)]
    return out

class P:
    def __init__(s, t): s.t, s.i = t, 0
    @property
    def c(s): return s.t[s.i] if s.i < len(s.t) else Tok("eof", "end of file", -1)
    def at(s, *v): return s.c.k in ("op", "kw", "id") and s.c.v in v
    def fail(s, want): raise Err(f"line {s.c.line}: expected {want}, found {s.c.v or 'end of line'!r}")
    def eat(s, v):
        if s.at(v): s.i += 1; return True
        return False
    def need(s, v):
        if not s.eat(v): s.fail(repr(v))
    def ident(s):
        if s.c.k != "id": s.fail("a name")
        s.i += 1; return s.t[s.i-1].v
    def nl(s):
        if s.c.k == "NL": s.i += 1; return
        if s.at("}", "DEDENT") or s.c.k == "eof": return
        s.fail("end of line")
    def skip(s):
        while s.c.k == "NL": s.i += 1
    def many(s, f, end):
        if s.at(end): return
        while True:
            f()
            if not s.eat(","): return
            if s.at(end): return
    def some(s, f, end):
        if s.at(end): s.fail("at least one item")
        s.many(f, end)
    def block(s, item):
        if s.eat("INDENT"): end = "DEDENT"
        elif s.eat("{"): end = "}"
        else: s.fail("a block")
        s.skip()
        if s.at(end): s.fail("at least one statement")
        while not s.at(end): item(); s.skip()
        s.i += 1
    # declarations
    def program(s):
        s.skip()
        while s.c.k != "eof": s.decl(); s.skip()
    def attrs(s):
        while s.eat("@"):
            s.ident()
            if s.eat("("): s.many(s.arg, ")"); s.need(")")
            s.skip()
    def decl(s):
        if s.eat("import"):
            s.path(); s.nl(); return
        s.attrs(); s.eat("pub")
        if s.at("fn", "comptime"): s.fn()
        elif s.eat("struct"): s.ident(); s.generics(); s.block(s.member)
        elif s.eat("enum"): s.ident(); s.generics(); s.block(s.variant)
        elif s.eat("contract"): s.ident(); s.generics(); s.block(lambda: (s.sig(), s.nl()))
        elif s.eat("extern"):
            if s.c.k != "str" or re.search(r"(?<!\{)(\{\{)*\{(?!\{)", s.c.v) and s.c.v[0] != "r": s.fail("an ABI name")
            s.i += 1
            if s.at("fn"):
                s.sig()
                if s.at("INDENT", "{"): s.block(s.stmt)
                else: s.nl()
            else: s.block(lambda: (s.sig(), s.nl()))
        elif s.eat("let"): s.ident(); s.opt_type(); s.need("="); s.expr(); s.nl()
        else: s.fail("a declaration")
    def member(s):
        s.eat("pub")
        if s.at("fn", "comptime"): s.fn(); return
        s.ident(); s.need(":"); s.type()
        if s.eat("="): s.expr()
        s.nl()
    def capital(s, want):
        w = s.ident()
        if w[0].isupper() != want: raise Err(f"line {s.t[s.i-1].line}: {w} must start with a {'capital' if want else 'small'} letter")
    def variant(s):
        s.capital(True)
        if s.eat("("): s.some(lambda: (s.ident(), s.need(":"), s.type()), ")"); s.need(")")
        s.nl()
    def fn(s): s.eat("comptime"); s.sig(); s.block(s.stmt)
    def generics(s):
        if s.eat("<"):
            def g():
                if s.eat("comptime"): s.ident(); s.need(":"); s.type(); return
                s.ident()
                if s.eat(":"):
                    s.path()
                    while s.eat("+"): s.path()
            s.some(g, ">"); s.need(">")
    def sig(s):
        s.need("fn"); s.ident(); s.generics(); s.need("(")
        def p():
            s.eat("comptime"); s.ident(); s.opt_type()
        s.many(p, ")"); s.need(")")
        if s.eat("->"): s.type()
        if s.eat("from"): s.ident(); [s.ident() for _ in iter(lambda: s.eat(","), False)]
        if s.eat("with"): s.path(); [s.path() for _ in iter(lambda: s.eat(","), False)]
    def path(s):
        s.ident()
        while s.at(".") : s.i += 1; s.ident()
    # types
    def opt_type(s):
        if s.eat(":"): s.type()
    def type(s):
        s.eat("?"); s.base()
        if s.eat("!"): s.type()
    def base(s):
        if s.eat("view") or s.eat("inout"): s.base()
        elif s.eat("any"): s.path()
        elif s.eat("["):
            s.type()
            if s.eat(";"): s.expr()
            s.need("]")
        elif s.eat("("): s.some(s.type, ")"); s.need(")")
        elif s.eat("fn"):
            s.need("("); s.many(s.type, ")"); s.need(")")
            if s.eat("->"): s.type()
            if s.eat("with"): s.path(); [s.path() for _ in iter(lambda: s.eat(","), False)]
        else: s.path(); s.targs()
    def targs(s):
        if s.at("<") and not s.c.sp:
            s.i += 1
            s.some(lambda: s.adv() if s.c.k == "num" else s.type(), ">"); s.need(">"); return True
    def adv(s): s.i += 1
    # statements
    def stmt(s):
        if s.eat("let") or s.eat("var"):
            s.names(); s.opt_type()
            if s.eat("="): s.expr()
            elif s.t[s.i-1].v in ("let", "var"): s.fail("=")
            s.end()
        elif s.eat("region"): s.ident(); s.block(s.stmt)
        elif s.eat("parallel"):
            if s.eat("for"): s.names(); s.need("in"); s.expr(ns=True)
            s.block(s.stmt)
        elif s.eat("if"):
            while True:
                s.expr(ns=True); s.block(s.stmt)
                k = s.i; s.skip()
                if not s.eat("else"): s.i = k; break
                if not s.eat("if"): s.block(s.stmt); break
        elif s.eat("while"): s.expr(ns=True); s.block(s.stmt)
        elif s.eat("for"): s.names(); s.need("in"); s.expr(ns=True); s.block(s.stmt)
        elif s.eat("match"): s.expr(ns=True); s.block(s.arm)
        elif s.eat("return"):
            if s.c.k != "NL" and not s.at("}", "DEDENT"): s.expr()
            s.end()
        elif s.eat("break") or s.eat("continue"): s.nl()
        elif s.at("@"): s.fail("a statement (attributes belong on declarations)")
        else:
            s.expr()
            if s.at(*ASSIGN): s.i += 1; s.expr()
            s.end()
    def end(s): s.nl()
    def names(s):
        if s.eat("("): s.some(s.ident, ")"); s.need(")")
        else: s.ident()
    def arm(s):
        while True:
            if s.c.k in ("num", "str") or s.at("true", "false", "none"): s.i += 1
            else:
                first = s.i; s.path(); last = s.t[s.i-1]
                if (s.at("(") or s.i > first + 1) and not last.v[0].isupper():
                    raise Err(f"line {last.line}: {last.v} must start with a capital letter")
                if s.eat("("): s.some(lambda: s.capital(False), ")"); s.need(")")
            if not s.eat(","): break
        if s.eat("if"): s.expr(ns=True)
        if s.eat("->"): s.expr(); s.end()
        else: s.block(s.stmt)
    # expressions
    def only_expr(s):
        s.expr(); s.skip()
        if s.c.k != "eof": s.fail("end of expression")
    def expr(s, ns=False, open_range=False):
        outer, s.open_range = getattr(s, "open_range", False), open_range
        s.value(ns)
        s.open_range = outer
    def value(s, ns):
        s.ns = ns
        s.binary(0)
        if s.eat("using"): s.binary(0)
        while s.at("??", "catch"):
            if s.eat("??"):
                if s.eat("return"):
                    if s.c.k not in ("NL", "eof") and not s.at(")", "]", "}", ",", ":", "DEDENT", "??", "catch", "using", "INDENT", "{"): s.expr()
                elif s.eat("break") or s.eat("continue"): pass
                else: s.binary(0)
            else:
                s.i += 1
                if s.eat("|"): s.ident(); s.need("|")
                s.block(s.stmt) if s.at("{", "INDENT") else s.expr()
        if s.eat("using"): s.binary(0)
    LEVELS = [("or",), ("and",), ("==", "!=", "<", "<=", ">", ">="), ("|",), ("^",), ("&",), ("<<", ">>"), ("..",),
              ("+", "-", "+%", "-%"), ("*", "/", "%", "*%")]
    def binary(s, l):
        if l == len(s.LEVELS): return s.unary()
        first = s.i
        s.binary(l + 1)
        n = 0
        while (s.at(*s.LEVELS[l]) and not (s.at("<") and not s.c.sp)) or (l == 6 and s.at(">") and s.t[s.i+1].v == ">" and not s.t[s.i+1].sp):
            if l == 2 and s.at(">") and s.t[s.i+1].v == ">" and not s.t[s.i+1].sp: return
            if l == 2 and n: s.fail("one comparison (write a < b and b < c)")
            while l == 2 and s.t[first].v in ("-", "not", "~", "try", "view", "inout", "comptime"):
                if s.t[first].v == "not": s.fail("( ) after 'not', as in: not (a == b)")
                first += 1
            s.i += 2 if l == 6 and s.at(">") else 1; n += 1
            if l == 7 and s.at("]") and s.open_range: return
            if l == 3 and s.at("|") and not s.c.sp: s.fail("a value (write 'or' instead of '||')")
            s.binary(l + 1)
    def unary(s):
        while s.at("-", "not", "~", "try", "view", "inout", "comptime"): s.i += 1
        s.postfix()
    def arg(s):
        if s.c.k == "id" and s.i + 1 < len(s.t) and s.t[s.i+1].v == "=": s.i += 2
        ns = getattr(s, "ns", False); s.expr(); s.ns = ns
    def fields(s):
        s.many(lambda: (s.ident(), s.need(":"), s.expr()), "}"); s.need("}")
    def postfix(s):
        s.primary()
        while True:
            if s.at("<") and not s.c.sp: s.targs()
            elif s.at("(") and not s.c.sp: s.i += 1; s.many(s.arg, ")"); s.need(")")
            elif s.at("[") and not s.c.sp:
                s.i += 1
                if s.eat("..") : s.at("]") or s.expr()
                else: s.expr(open_range=True)
                s.need("]")
            elif s.at(".{") and not s.c.sp: s.i += 1; s.fields()
            elif s.at("."): s.i += 1; s.ident()
            else: return
    def primary(s):
        t = s.c
        if t.k in ("num", "str"): s.i += 1
        elif s.at("true", "false", "none"): s.i += 1
        elif t.k == "id": s.i += 1
        elif s.eat("("): s.some(s.arg, ")"); s.need(")")
        elif s.eat("["): s.many(s.arg, "]"); s.need("]")
        elif s.eat(".{"): s.fields()
        elif s.eat("match"): s.expr(ns=True); s.block(s.arm)
        elif s.eat("|"):
            s.many(lambda: (s.ident(), s.opt_type()), "|"); s.need("|")
            s.block(s.stmt) if s.at("{", "INDENT") else s.expr()
        else: s.fail("an expression")

def parse(src): P(lex(src)).program()

def main():
    bad = n = 0
    if sys.argv[1] == "--md":
        text = open(sys.argv[2], encoding="utf-8-sig").read()
        items = [(f"block at line {text[:m.start()].count(chr(10))+1}", m[1]) for m in re.finditer(r"```gijk\n(.*?)```", text, re.S)]
    else: items = [(f, open(f, encoding="utf-8-sig").read()) for f in sys.argv[1:]]
    for name, src in items:
        n += 1
        try: parse(src)
        except Err as e: bad += 1; print(f"{name}: {e}")
        except (ValueError, IndexError, RecursionError) as e: bad += 1; print(f"{name}: {type(e).__name__} {e}")
    print(f"{n} checked, {bad} failed"); sys.exit(bool(bad))

if __name__ == "__main__": main()
