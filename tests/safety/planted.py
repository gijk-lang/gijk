"""Known mistakes. Each one brings its own values, so it is wrong wherever it stands. `#` becomes a number, which keeps the
names of two programs apart. gijk must report an error of the memory rules (E03..) in one of its lines."""
from generate import Node

MISTAKES = {
    "a view of a map, and the map changes": '''
var a# = some_names(3)
let v# = view a#
a#.insert(key(9), made(1))
look("{v#}")''',
    "a view of a map value, and its key is removed": '''
var a# = some_names(3)
let v# = a#.get(key(0))
let _b# = a#.remove(key(0))
if v# != none:
    look(v#)''',
    "a view of a map value, and the key gets a new value": '''
var a# = some_names(3)
let v# = found(a#, 0)
refill(inout a#, 0)
if v# != none:
    look(v#)''',
    "a map changes while a loop looks at it": '''
var a# = some_names(3)
for (k#, w#) in a#:
    a#.insert(made(1), w#.copy())''',
    "a set changes while a loop looks at it": '''
var a# = some_set(3)
for k# in a#:
    let _b# = a#.insert(k#.upper())''',
    "a list grows while a loop looks at it": '''
var a# = some_tags(3)
for k# in a#:
    a#.append(k#.copy())''',
    "a list is cleared inside of a loop, in a branch with break": '''
var a# = some_tags(3)
for k# in a#:
    if k#.len > 3:
        a#.clear()
        look(k#)
        break''',
    "two ways to change a map": '''
var a# = some_names(3)
let v# = a#.get_mut(key(0))
a#.clear()
if v# != none:
    v#.push("more")''',
    "a view of a field, and the field gets a new value": '''
var a# = an_item(1)
let v# = a#.name.as_str()
a#.name = made(2)
look(v#)''',
    "a view of a field, and the whole struct gets a new value": '''
var a# = a_box(1)
let v# = view a#.item.tags
a# = a_box(2)
look("{v#}")''',
    "a view of a field that moves away": '''
var a# = an_item(1)
let v# = name_of(a#)
let b# = joined(a#, made(1))
look(v#)
look(b#.name)''',
    "a view of an inner list while it changes": '''
var a# = a_box(1)
let v# = view a#.parts[0]
a#.parts.append(an_item(1))
look(v#.name)''',
    "a list is lent twice in one call": '''
var a# = a_box(1)
exchange(inout a#.item.tags, inout a#.item.tags)''',
    "a struct and its field are lent in one call": '''
var a# = an_item(1)
retag(inout a#, inout a#.tags)''',
    "a list that grows in a call": '''
var a# = some_tags(1)
let v# = view a#[0]
grow(inout a#, v#.copy())
look(v#)''',
    "a sorted list with a view of an item": '''
var a# = some_tags(3)
let v# = view a#[0]
a#.sort()
look(v#)''',
    "a text that grows under a view": '''
var a# = made(1)
let v# = a#.trim()
a#.push(" and more")
look(v#)''',
    "a word of a text that is replaced": '''
var a# = made(1)
let v# = first_word(a#)
a# = a#.upper()
look(v#)''',
    "a value is used after it moved into a list": '''
let a# = made(1)
var b# = some_tags(1)
b#.append(a#)
look(a#)''',
    "a value is used after it moved into a field": '''
let a# = made(1)
var b# = an_item(1)
b#.name = a#
look(a#)''',
    "a value moves in every round of a loop": '''
let a# = made(1)
var b# = some_tags(1)
for i# in 0..3:
    b#.append(a#)''',
    "a value moves on one way only": '''
let a# = made(1)
if made(2).len > 3:
    let b# = a#
look(a#)''',
    "a value moves before break": '''
let a# = made(1)
var b# = some_tags(1)
for i# in 0..3:
    if i# == 1:
        b#.append(a#)
        break
look(a#)''',
    "a value moves before continue": '''
let a# = made(1)
var b# = some_tags(1)
for i# in 0..3:
    if i# == 1:
        b#.append(a#)
        continue
    b#.append(made(i#))''',
    "a value moves in the code for an error": '''
let a# = made(1)
var b# = some_tags(1)
for i# in 0..2:
    let c# = risky(3) catch |e#|:
        b#.append(a#)
        break
look(a#)''',
    "a field moves out of a struct": '''
let a# = an_item(1)
let b# = a#.name
look(b#)
look("{a#}")''',
    "an item moves out of a list": '''
let a# = some_tags(1)
let b#: String = a#[0]
look(b#)''',
    "a value moves out of a view": '''
let a# = a_box(1)
let v# = view a#.item
var b# = some_tags(1)
b#.append(v#.name)
look(v#.name)''',
    "a view into an enum that gets a new case": '''
var a# = Shape.Named(made(1))
match a#:
    Named(m#):
        a# = Shape.Dot
        look(m#)
    _:
        tick()''',
    "a view into an optional that becomes none": '''
var a#: ?String = made(1)
match a#:
    none:
        tick()
    m#:
        a# = none
        look(m#)''',
    "a view of an error that ended": '''
var v#: str = "x"
for i# in 0..2:
    let a# = risky(3) catch |e#|:
        match e#:
            Bad(t#):
                v# = t#
            _:
                tick()
        break
look(v#)''',
    "a view of something from inside of a loop": '''
var v#: str = "x"
for i# in 0..3:
    let a# = made(i#)
    v# = a#
look(v#)''',
    "a view of a loop's own value after break": '''
var v#: str = "x"
while v#.len > 0:
    let a# = made(1)
    v# = a#.trim()
    break
look(v#)''',
    "memory of a region in a list outside": '''
var a# = some_tags(1)
region r#:
    a#.append("text {1}" using r#)''',
    "memory of a region in a map outside": '''
var a# = some_names(1)
region r#:
    a#.insert(key(1), "text {1}" using r#)''',
    "memory of a region as a key outside": '''
var a# = some_set(1)
region r#:
    let _b# = a#.insert("text {1}" using r#)''',
    "memory of a region in a field outside": '''
var a# = an_item(1)
region r#:
    a#.name = "text {1}" using r#''',
    "memory of a region in an optional field outside": '''
var a# = an_item(1)
region r#:
    a#.note = "text {1}" using r#
look("{a#}")''',
    "memory of a region in an enum outside": '''
var a# = Shape.Dot
region r#:
    a# = Shape.Named("text {1}" using r#)
look("{a#}")''',
    "memory of a region through a call": '''
var a# = an_item(1)
region r#:
    rename(inout a#, "text {1}" using r#)''',
    "memory of a region after break": '''
var a#: String = made(1)
for i# in 0..2:
    region r#:
        a# = "text {i#}" using r#
        break
look(a#)''',
    "a region is emptied under a map": '''
region r#:
    var a# = Map<String, String>.new() using r#
    a#.insert(key(1), made(1))
    r#.reset()
    look("{a#}")''',
    "a region is emptied in a loop": '''
region r#:
    var a#: str = "x"
    for i# in 0..2:
        let b# = "text {i#}" using r#
        a# = b#
        r#.reset()
    look(a#)''',
}

def nodes(lines, number):
    """Lines with indentation become one node, which renders them again."""
    return Node("planted", [l.replace("#", f"_{number}") for l in lines])

def pick(rng, number):
    name = rng.choice(list(MISTAKES))
    return name, nodes(MISTAKES[name].strip("\n").split("\n"), "z" + number)
