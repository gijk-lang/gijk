(line_comment) @comment
(block_comment) @comment

(text) @string
(raw_text) @string
(escape) @string.escape
(value ["{" "}"] @punctuation.special)
(number) @number
[(true) (false) (none)] @constant.builtin

(identifier) @variable
((identifier) @constant (#match? @constant "^[A-Z][A-Z0-9_]+$"))
(parameter name: (identifier) @variable.parameter)
(closure_parameter name: (identifier) @variable.parameter)
(named_argument name: (identifier) @variable.parameter)
((identifier) @variable.builtin (#eq? @variable.builtin "self"))
(field name: (identifier) @property)
(field_value name: (identifier) @property)
(member name: (identifier) @property)

(function name: (identifier) @function)
(signature name: (identifier) @function)
(call function: (identifier) @function)
(call function: (member name: (identifier) @function.method))
(call function: (generic (identifier) @function))
((call function: (identifier) @function.builtin) (#any-of? @function.builtin "print" "format"))

(struct name: (identifier) @type)
(enum name: (identifier) @type)
(contract name: (identifier) @type)
(type_parameter name: (identifier) @type)
(named_type (path (identifier) @type))
(case name: (identifier) @constructor)
(case_pattern (path (identifier) @constructor) (#match? @constructor "^[A-Z]"))
((named_type (path (identifier) @type.builtin))
  (#any-of? @type.builtin "i8" "i16" "i32" "i64" "isize" "u8" "u16" "u32" "u64" "usize" "f32" "f64" "bool" "str" "String" "List" "Map" "Set" "Pool" "Handle" "Region" "void" "rawptr" "c_int" "c_str"))

(attribute "@" @attribute name: (identifier) @attribute)

[
  "let" "var" "fn" "struct" "enum" "contract" "extern" "import" "pub" "comptime" "region" "parallel" "using" "view" "inout"
  "any" "with" "from" "and" "or" "not" "in"
] @keyword
["if" "else" "match" "for" "while" "return" "break" "continue" "try" "catch"] @keyword.control

(binary operator: _ @operator)
(unary operator: ["-" "~"] @operator)
["=" "+=" "-=" "*=" "/=" "%=" "&=" "|=" "^=" "<<=" ">>=" "+%=" "-%=" "*%=" ".." "??" "->" "?" "!"] @operator
["(" ")" "[" "]" "{" "}" ".{"] @punctuation.bracket
["," ":" "." ";"] @punctuation.delimiter
