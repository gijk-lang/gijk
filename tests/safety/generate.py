"""Makes random programs from the parts of Gijk that the Lean model does not have: fields, maps, sets, enums, texts, `?T`,
errors, `break`, `continue` and early `return`, together with regions, views, moves and calls.

The programs have correct names and types, and break the memory rules as often as chance wants."""
import random

HEADER = '''struct Item:
    name: String
    tags: List<String>
    note: ?String

struct Box:
    item: Item
    names: Map<String, String>
    parts: List<Item>

enum Shape:
    Dot
    Named(label: String)
    Both(left: Item, right: String)

enum Oops:
    Bad(text: String)
    Worse(item: Item)

// Texts are made while the program runs, so that they always own memory.
fn made(n: i64) -> String:
    return "a text that is made for number {n}"

fn some_tags(n: i64) -> List<String>:
    var out = List<String>.new()
    for i in 0..n % 3 + 1:
        out.append(made(i))
    return out

fn an_item(n: i64) -> Item:
    if n % 2 == 0:
        return Item.{ name: made(n), tags: some_tags(n), note: none }
    return Item.{ name: made(n), tags: some_tags(n), note: made(n) }

fn some_names(n: i64) -> Map<String, String>:
    var out = Map<String, String>.new()
    for i in 0..n % 4 + 1:
        out.insert(key(i), made(i))
    return out

fn some_parts(n: i64) -> List<Item>:
    var out = List<Item>.new()
    for i in 0..n % 3 + 1:
        out.append(an_item(i))
    return out

fn some_set(n: i64) -> Set<String>:
    var out = Set<String>.new()
    for i in 0..n % 4 + 1:
        let _new = out.insert(key(i))
    return out

fn a_box(n: i64) -> Box:
    return Box.{ item: an_item(n), names: some_names(n), parts: some_parts(n) }

fn a_shape(n: i64) -> Shape:
    if n % 3 == 0:
        return Shape.Dot
    if n % 3 == 1:
        return Shape.Named(made(n))
    return Shape.Both(an_item(n), made(n))

fn perhaps(n: i64) -> ?String:
    if n % 2 == 0:
        return none
    return made(n)

fn key(n: i64) -> String:
    return "a key with the number {n % 5}"

fn risky(n: i64) -> String ! Oops:
    if n % 5 == 3:
        return Oops.Bad(made(n))
    if n % 5 == 4:
        return Oops.Worse(an_item(n))
    return made(n)

fn risky_item(n: i64) -> Item ! Oops:
    return Item.{ name: try risky(n), tags: some_tags(n), note: none }

fn name_of(x: view Item) -> str from x:
    return x.name

fn longer(a: str, b: str) -> str from a, b:
    if a.len > b.len:
        return a
    return b

fn found(m: view Map<String, String>, n: i64) -> ?view String from m:
    return m.get(key(n))

fn first_word(s: str) -> str:
    for word in s.split():
        return word
    return s

fn rename(x: inout Item, s: String):
    x.name = s

fn grow(xs: inout List<String>, s: String):
    xs.append(s)

fn exchange(a: inout List<String>, b: inout List<String>):
    let old = a.pop()
    a.append(b.pop() ?? made(1))
    b.append(old ?? made(2))

fn retag(x: inout Item, tags: inout List<String>):
    tags.append(x.name.copy())
    x.tags = [made(1)]

fn refill(m: inout Map<String, String>, n: i64):
    m.insert(key(n), made(n))
    if n % 3 == 0:
        m.clear()

fn joined(x: Item, s: String) -> Item from x:
    var y = x
    y.name = s.copy()
    return y

fn swapped(a: String, b: String, n: i64) -> String from a, b:
    if n % 2 == 0:
        return a
    return b

// Reads every byte.
fn look(s: str):
    if s.contains("\\n\\n"):
        print("never")

// What a view shows must stay the same for as long as it is used.
fn same(now: str, before: str):
    if now != before:
        print("CHANGED: {before} became {now}")

fn tick():
    return

'''

class Node:
    """A statement: its lines, and the blocks below some of them."""
    def __init__(self, kind, parts): self.kind, self.parts, self.at = kind, parts, None
    def render(self, out, depth):
        self.first = len(out)
        for p in self.parts:
            if isinstance(p, str): out.append("    " * depth + p)
            else: p.render(out, depth + 1)
        self.last = len(out)
    def blocks(self): return [p for p in self.parts if isinstance(p, Block)]

class Block:
    def __init__(self, nodes): self.nodes = nodes
    def render(self, out, depth):
        if not self.nodes: out.append("    " * depth + "tick()")
        for n in self.nodes: n.render(out, depth)
    def walk(self):
        for n in self.nodes:
            yield n
            for b in n.blocks(): yield from b.walk()
    def drop(self, bad):
        self.nodes = [n for n in self.nodes if n not in bad]
        for n in self.nodes:
            for b in n.blocks(): b.drop(bad)

class Function:
    def __init__(self, head, body): self.head, self.body = head, body
    def render(self, out):
        self.first = len(out)
        out.append(self.head)
        self.body.render(out, 1)
        self.last = len(out)
        out.append("")

OWNED = {"S": "String", "Item": "Item", "Box": "Box", "L": "List<String>", "P": "List<Item>", "M": "Map<String, String>",
         "Q": "Set<String>", "E": "Shape", "O": "?String"}
FRESH = {"S": "made({n})", "Item": "an_item({n})", "Box": "a_box({n})", "L": "some_tags({n})", "P": "some_parts({n})", "M": "some_names({n})",
         "Q": "some_set({n})", "E": "a_shape({n})", "O": "perhaps({n})"}
FIELDS = {"Item": [("name", "S"), ("tags", "L"), ("note", "O")], "Box": [("item", "Item"), ("names", "M"), ("parts", "P")]}

class Var:
    # how: "own", "view" or "inout"; a "T" is a `str`
    def __init__(self, name, type, how, changes): self.name, self.type, self.how, self.changes = name, type, how, changes

class Maker:
    def __init__(self, rng, prefix): self.r, self.prefix, self.count = rng, prefix, 0

    def fresh(self, word):
        self.count += 1
        return f"{word}{self.count}"
    def chance(self, p): return self.r.random() < p
    def n(self):
        numbers = [v.name for v in self.vars if v.type == "n"]
        if self.chance(0.25): return str(self.r.randrange(12))
        return f"{self.r.choice(numbers)} + {self.r.randrange(9)}"

    # ---- Places: (path, type, can it be changed, how the variable has it) ----
    def places(self, *types, change=False):
        out = []
        def add(path, t, changes, how, depth):
            if (not types or t in types) and (changes or not change): out.append((path, t, changes, how))
            for field, ft in FIELDS.get(t, ()):
                if depth < 3: add(f"{path}.{field}", ft, changes, how, depth + 1)
        for v in self.vars:
            if v.type in OWNED: add(v.name, v.type, v.changes or v.how == "inout", v.how, 0)
        # Newer variables and parts of others are more interesting.
        return out[-14:] if self.chance(0.6) else out
    def place(self, *types, change=False):
        all = self.places(*types, change=change)
        return self.r.choice(all) if all else None

    def where(self): return f" using {self.r.choice(self.regions)}" if self.regions and self.chance(0.7) else ""

    def value(self, t, region=True):
        """An owned value of this type."""
        pick, p = self.r.random(), self.place(t)
        if pick < 0.30 and (own := [q for q in self.places(t) if q[3] == "own" or q[3] == "inout" and "." in q[0]]): return self.r.choice(own)[0]  # moves it
        if pick < 0.55 and p: return p[0] + ".copy()" + (self.where() if region else "") if t in ("S", "L", "M", "Q") else FRESH[t].format(n=self.n())
        if t == "S":
            s = self.text()
            if self.regions and self.chance(0.3): return f"\"new {{{self.n()}}} text that is long enough\"{self.where()}"
            if pick < 0.62 and s: return f"{s}.copy(){self.where()}"
            if pick < 0.75: return f"\"new {{{self.n()}}} text that is long enough\"{self.where()}"
            if pick < 0.80 and self.fails: return f"try risky({self.n()})"
            if pick < 0.85: return f"risky({self.n()}) catch made({self.n()})"
            if pick < 0.88 and (o := self.place("O")): return f"{o[0]} ?? made({self.n()})"
            if pick < 0.91: return f"swapped({self.value('S')}, {self.value('S')}, {self.n()})"
            if pick < 0.94 and s: return f"{s}.upper()"
        if t == "Item":
            if pick < 0.70: return f"Item.{{ name: {self.value('S')}, tags: {self.value('L')}, note: {self.r.choice(['none', self.value('S')])} }}"
            if pick < 0.76 and self.fails: return f"try risky_item({self.n()})"
            if pick < 0.82: return f"joined({self.value('Item')}, {self.value('S')})"
        if t == "L" and self.regions and pick < 0.75: return f"List<String>.new(){self.where()}"
        if t == "M" and self.regions and pick < 0.75: return f"Map<String, String>.new(){self.where()}"
        if t == "L" and pick < 0.80: return f"[{self.value('S')}, {self.value('S')}]"
        if t == "E" and pick < 0.70: return f"Shape.Named({self.value('S')})"
        if t == "E" and pick < 0.80: return f"Shape.Both({self.value('Item')}, {self.value('S')})"
        if t == "O" and pick < 0.65: return "none"
        if t == "O" and pick < 0.90: return self.value("S")
        return FRESH[t].format(n=self.n())

    def text(self):
        """A `str` that looks at something, or None."""
        options = [v.name for v in self.vars if v.type == "T"] * 2
        for p in self.places("S")[-6:]: options += [f"{p[0]}.as_str()", f"{p[0]}.trim()", f"first_word({p[0]})"]
        for p in self.places("Item")[-3:]: options.append(f"name_of({p[0]})")
        if not options: return None
        if self.chance(0.2): return f"longer({self.r.choice(options)}, {self.r.choice(options)})"
        return self.r.choice(options)

    # ---- Statements ----
    def watch(self, name):
        """A view, and a copy of what it shows. Later uses compare the two."""
        self.watched.append((name, name + "_was"))
        return f"let {name}_was = \"{{{name}}}\""

    def scoped(self, size, new=(), loops=None):
        keep = len(self.vars), len(self.watched), self.loops
        self.vars += new
        lines = []
        for v in new:
            if v.how == "view" or v.type == "T": lines.append(Node("snapshot", [self.watch(v.name)]))
        if loops is not None: self.loops = loops
        self.depth += 1
        nodes = lines + self.statements(size)
        self.depth -= 1
        del self.vars[keep[0]:], self.watched[keep[1]:]
        self.loops = keep[2]
        return Block(nodes)

    def statements(self, size):
        out = []
        while size > 0:
            node, cost = self.statement(size)
            if node: out.append(node)
            size -= cost
        if self.watched and self.chance(0.7): out.append(self.use())
        return out

    def use(self):
        v, was = self.r.choice(self.watched)
        return Node("use of a view", [f"same(\"{{{v}}}\", {was})"])

    def statement(self, size):
        kinds = [self.declare] * 6 + [self.see] * 5 + [self.assign] * 4 + [self.change] * 7 + [self.read] * 2 + [self.call] * 5
        if self.watched: kinds += [self.use_one] * 6
        if self.depth < 3 and size > 2: kinds += [self.branch] * 3 + [self.loop] * 4 + [self.match] * 2 + [self.region] * 3 + [self.look_up] * 5 + [self.failing] * 2
        if self.loops: kinds += [self.leave] * 2
        if self.depth > 1: kinds += [self.early]
        if self.regions: kinds += [self.reset]
        return self.r.choice(kinds)(size)

    def use_one(self, _): return self.use(), 1
    def declare(self, _):
        t = self.r.choice(list(OWNED))
        value, name = self.value(t), self.fresh("x")
        self.vars.append(Var(name, t, "own", True))
        return Node("variable", [f"var {name}: {OWNED[t]} = {value}"]), 1
    def see(self, _):
        name = self.fresh("v")
        if self.chance(0.5) and (s := self.text()):
            self.vars.append(Var(name, "T", "view", False))
            return Node("str", [f"let {name} = {s}", self.watch(name)]), 1
        p = self.place()
        if not p: return None, 1
        self.vars.append(Var(name, p[1], "view", False))
        return Node("view", [f"let {name} = view {p[0]}", self.watch(name)]), 1
    def assign(self, _):
        p = self.place(change=True)
        if not p or p[0].startswith("g"): return None, 1  # the name of a `?inout T` stands for the optional there
        if self.chance(0.15) and (q := self.place(p[1], change=True)) and "inout" not in (p[3], q[3]):
            t = self.fresh("t")
            return Node("swap by hand", [f"let {t} = {p[0]}", f"{p[0]} = {q[0]}", f"{q[0]} = {t}"]), 1
        return Node("assignment to a field" if "." in p[0] else "assignment", [f"{p[0]} = {self.value(p[1])}"]), 1
    def change(self, _):
        p = self.place("L", "P", "M", "Q", "S", change=True)
        if not p: return None, 1
        x, t = p[0], p[1]
        out = self.fresh("t")
        if t == "L": line = self.r.choice([f"{x}.append({self.value('S')})", f"{x}.append({self.value('S')})", f"let {out} = {x}.pop()", f"{x}.clear()", f"{x}.sort()", f"{x}.reverse()", f"grow(inout {x}, {self.value('S')})"])
        elif t == "P": line = self.r.choice([f"{x}.append({self.value('Item')})", f"let {out} = {x}.pop()", f"{x}.clear()", f"{x}.reverse()"])
        elif t == "M": line = self.r.choice([f"{x}.insert({self.value('S')}, {self.value('S')})", f"let {out} = {x}.insert(key({self.n()}), {self.value('S')})", f"let {out} = {x}.remove(key({self.n()}))", f"{x}.clear()", f"refill(inout {x}, {self.n()})"])
        elif t == "Q": line = self.r.choice([f"let {out} = {x}.insert({self.value('S')})", f"let {out} = {x}.remove(key({self.n()}))", f"{x}.clear()"])
        else: line = self.r.choice([f"{x}.push(\" and more\")", f"{x}.push({self.text() or x})", f"{x}.clear()"])
        return Node({"L": "list", "P": "list of structs", "M": "map", "Q": "set", "S": "text"}[t] + " changes", [line]), 1
    def read(self, _):
        p = self.place()
        return (Node("read", [f"look(\"{{{p[0]}}}\")"]) if p else None), 1
    def call(self, _):
        if (p := self.place("Item", change=True)) and self.chance(0.5): return Node("call with inout", [f"rename(inout {p[0]}, {self.value('S')})"]), 1
        if not self.others: return None, 1
        f = self.r.choice(self.others)
        args = []
        for t, how in f.params:
            if t == "n": args.append(self.n())
            elif t == "T": args.append(self.text() or '"plain"')
            elif how == "own": args.append(self.value(t))
            else:
                p = self.place(t, change=how == "inout")
                if not p: return None, 1
                args.append(("inout " if how == "inout" else "") + p[0])
        call = f"{f.name}({', '.join(args)})"
        name = self.fresh("c")
        if f.fails: call = f"try {call}" if self.fails and self.chance(0.6) else None
        if call is None: return None, 1
        if f.result == "T":
            self.vars.append(Var(name, "T", "view", False))
            return Node("call that gives a view", [f"let {name} = {call}", self.watch(name)]), 1
        if f.result:
            self.vars.append(Var(name, f.result, "own", True))
            return Node("call that gives a value", [f"var {name} = {call}"]), 1
        return Node("call", [call]), 1
    def branch(self, size):
        size = self.r.randrange(1, size)
        test = f"({self.n()}) % {self.r.randrange(2, 4)} == {self.r.randrange(2)}"
        parts = [f"if {test}:", self.scoped(size)]
        if self.chance(0.5): parts += ["else:", self.scoped(self.r.randrange(1, 4))]
        return Node("if", parts), size + 1
    def loop(self, size):
        size = self.r.randrange(1, size)
        name, p, pick = self.fresh("e"), self.place("L", "P", "M", "Q"), self.r.random()
        if not p or pick < 0.25:
            return Node("counting loop", [f"for {name} in 0..3:", self.scoped(size, [Var(name, "n", "own", False)], True)]), size + 1
        if pick < 0.4:
            return Node("while", [f"var {name} = 0", f"while {name} < 3:", Block([Node("count", [f"{name} += 1"])] + self.scoped(size, [Var(name, "n", "own", False)], True).nodes)]), size + 1
        if p[1] == "M":
            other = self.fresh("e")
            return Node("loop over a map", [f"for ({name}, {other}) in {p[0]}:", self.scoped(size, [Var(name, "S", "view", False), Var(other, "S", "view", False)], True)]), size + 1
        item = "Item" if p[1] == "P" else "S"
        if p[1] != "Q" and p[2] and self.chance(0.4):
            return Node("loop that changes a list", [f"for {name} in inout {p[0]}:", self.scoped(size, [Var(name, item, "inout", False)], True)]), size + 1
        return Node("loop over a " + ("set" if p[1] == "Q" else "list"), [f"for {name} in {p[0]}:", self.scoped(size, [Var(name, item, "view", False)], True)]), size + 1
    def match(self, size):
        p = self.place("E")
        if not p: return None, 1
        a, b, c = self.fresh("m"), self.fresh("m"), self.fresh("m")
        arm = lambda *new: self.scoped(self.r.randrange(1, size), new)
        arms = [Node("arm", [f"Named({a}):", arm(Var(a, "S", "view", False))]), Node("arm", [f"Both({b}, {c}):", arm(Var(b, "Item", "view", False), Var(c, "S", "view", False))]), Node("arm", ["_:", arm()])]
        return Node("match", [f"match {p[0]}:", Block(arms)]), size
    def region(self, size):
        size, name = self.r.randrange(1, size), self.fresh("r")
        self.regions.append(name)
        block = self.scoped(size)
        self.regions.pop()
        # What the block changed is looked at again.
        return Node("region", [f"region {name}:", block] + [f"look(\"{{{p[0]}}}\")" for p in self.places(change=True)[-4:] if self.chance(0.5)]), size + 1
    def look_up(self, size):
        size, name = self.r.randrange(1, size), self.fresh("g")
        p = self.place("L", "P", "M", "O")
        if not p: return None, 1
        x, t = p[0], p[1]
        if t == "O": return Node("match on an optional", [f"match {x}:", Block([Node("arm", ["none:", Block([])]), Node("arm", [f"{name}:", self.scoped(size, [Var(name, "S", "view", False)])])])]), size + 1
        item = "Item" if t == "P" else "S"
        if t == "M" and p[2] and self.chance(0.4):
            return Node("get_mut", [f"let {name} = {x}.get_mut(key({self.n()}))", f"if {name} != none:", self.scoped(size, [Var(name, item, "inout", False)])]), size + 1
        if t == "M": get = self.r.choice([f"{x}.get(key({self.n()}))", f"found({x}, {self.n()})"])
        elif self.chance(0.4): return Node("view of an item", [f"if {x}.len > 0:", Block([Node("view", [f"let {name} = view {x}[usize({self.n()}) % {x}.len]"])] + self.scoped(size, [Var(name, item, "view", False)]).nodes)]), size + 1
        else: get = f"{x}.get(usize({self.n()}))"
        return Node("get", [f"let {name} = {get}", f"if {name} != none:", self.scoped(size, [Var(name, item, "view", False)])]), size + 1
    def failing(self, size):
        size, name, e = self.r.randrange(1, size), self.fresh("x"), self.fresh("o")
        handler = self.scoped(size, [Var(e, "Oops", "own", False)])
        # The handler must leave, or give a value.
        arms = [Node("arm", [f"match {e}:", Block([Node("arm", ["Bad(why):", Block([Node("read", ["look(why)"])] + ([Node("assignment", [f"{q[0]} = why.copy()"])] if (q := self.place("S", change=True)) and self.chance(0.3) else []))]), Node("arm", ["Worse(it):", Block([Node("read", ["look(it.name)"])])])])])] if self.chance(0.6) else []
        leave = self.r.choice((["break", "continue"] if self.loops else []) + [self.back()])
        self.vars.append(Var(name, "S", "own", True))
        return Node("catch", [f"var {name} = risky({self.n()}) catch |{e}|:", Block(handler.nodes + arms + [Node("leave", [leave])])]), size + 2
    def back(self):
        if self.fails and self.chance(0.4): return f"return {self.r.choice(['Oops.Bad', 'Oops.Worse'])}(".replace("Bad(", f"Bad({self.value('S')})").replace("Worse(", f"Worse({self.value('Item')})")
        if self.result is None: return "return"
        return f"return {self.text() or self.params_text}" if self.result == "T" else f"return {self.value(self.result)}"
    def leave(self, _): return Node("break or continue", [f"if ({self.n()}) % 3 == 0:", Block([Node("leave", [self.r.choice(["break", "continue"])])])]), 1
    def early(self, _): return Node("early return", [f"if ({self.n()}) % 4 == 1:", Block([Node("leave", [self.back()])])]), 1
    def reset(self, _): return Node("reset", [f"{self.r.choice(self.regions)}.reset()"]), 1

    # ---- Functions ----
    def function(self, name, size, others, top):
        self.vars, self.watched, self.regions, self.loops, self.depth, self.others = [], [], [], False, 1, others
        params = [("n", "own")]
        if not top:
            for _ in range(self.r.randrange(1, 4)):
                t = self.r.choice(["T", "T", *OWNED])
                params.append((t, "view" if t == "T" else "own" if t == "O" else self.r.choice(["own", "view", "inout"])))
        words = []
        self.params_text = None
        for i, (t, how) in enumerate(params):
            p = f"p{i}"
            self.vars.append(Var(p, t, how, False))
            words.append(f"{p}: " + ("i64" if t == "n" else "str" if t == "T" else ("" if how == "own" else how + " ") + OWNED[t]))
        self.fails = top or self.chance(0.4)
        texts = [f"p{i}" for i, (t, how) in enumerate(params) if t == "T" or how in ("view", "inout") and t in ("S", "Item")]
        owned = [t for t, how in params if how == "own" and t != "n"]
        self.result = None
        origin = ""
        if not top and self.chance(0.7):
            if texts and self.chance(0.6):
                self.result = "T"
                self.params_text = self.r.choice(texts)
                if self.vars[int(self.params_text[1:])].type == "Item": self.params_text += ".name"
                origin = " from " + ", ".join(sorted({self.params_text.split(".")[0], *self.r.sample(texts, self.r.randrange(len(texts) + 1))}))
            else: self.result = self.r.choice(owned or list(OWNED)); origin = "" if not owned else " from " + ", ".join(f"p{i}" for i, (t, how) in enumerate(params) if how == "own" and t != "n")
        head = f"fn {self.prefix}{name}({', '.join(words)}) -> " + {None: "void", "T": "str"}.get(self.result, OWNED.get(self.result, "")) + (" ! Oops" if self.fails else "") + origin + ":"
        for p, how in [(f"p{i}", how) for i, (t, how) in enumerate(params) if t != "n"]:
            if how == "view": self.watched.append((p, p + "_was"))
        body = [Node("snapshot", [f"let {p}_was = \"{{{p}}}\""]) for p, _ in self.watched] + self.statements(size)
        if self.result: body.append(Node("last return", [self.back()]))
        f = Function(head, Block(body))
        f.name, f.params, f.result, f.fails = f"{self.prefix}{name}", params, self.result, self.fails
        # What stands there when the last return does not pass the rules.
        f.end = None if not self.result else f"return {self.params_text}" if self.result == "T" else f"return {FRESH[self.result].format(n='p0')}"
        return f

def program(seed, number):
    """The functions of one program. The last one is the one to call."""
    rng = random.Random(f"{seed}/{number}")
    maker = Maker(rng, f"g{number}_")
    functions = []
    for i in range(rng.choice([0, 1, 1, 2])): functions.append(maker.function(f"f{i}", rng.randrange(3, 12), list(functions), False))
    functions.append(maker.function("main", rng.randrange(8, 30), list(functions), True))
    return functions
