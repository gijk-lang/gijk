// The grammar of SPEC 3.1 for Tree-sitter. Editors use it for colours, folding and selecting code. It accepts a little more
// than gijk does: gijk itself reports the mistakes.

// A block comment, with block comments inside it.
function comment_after_start(depth) {
  const inside = depth === 0 ? '' : `|/+\\*${comment_after_start(depth - 1)}`;
  return `([^*/]|\\*+[^*/]|/+[^*/]${inside})*\\*+/`;
}

const list = rule => seq(rule, repeat(seq(',', rule)), optional(','));
const names = rule => seq(rule, repeat(seq(',', rule)));

const P = { catch: 1, using: 2, or: 3, and: 4, compare: 5, bit_or: 6, bit_xor: 7, bit_and: 8, shift: 9, range: 10, add: 11, multiply: 12, unary: 13, postfix: 14 };

export default grammar({
  name: 'gijk',

  // Written in src/scanner.c: where a line ends, and where a block with ":" starts and ends.
  externals: $ => [$._newline, $._indent, $._dedent, $._never],
  extras: $ => [/\s/, $.line_comment, $.block_comment],
  word: $ => $.identifier,
  supertypes: $ => [$._declaration, $._statement, $._expression, $._type],

  rules: {
    source_file: $ => repeat($._declaration),

    line_comment: _ => /\/\/[^\n]*/,
    block_comment: _ => token(new RegExp('/\\*' + comment_after_start(3))),

    // ---- Declarations ----

    _declaration: $ => choice($.import, $.function, $.struct, $.enum, $.contract, $.extern, $.constant),
    import: $ => seq('import', field('path', $.path), $._newline),
    path: $ => prec.left(seq($.identifier, repeat(seq('.', $.identifier)))),

    attribute: $ => seq('@', field('name', $.identifier), optional($.arguments), optional($._newline)),
    _front: $ => choice(repeat1($.attribute), seq(repeat($.attribute), 'pub')),

    function: $ => seq(optional($._front), optional('comptime'), $._signature, field('body', $.block)),
    _signature: $ => seq('fn', field('name', $.identifier), optional($.type_parameters), $.parameters,
      optional(seq('->', field('result', $._type))), optional($.from), optional($.with)),
    signature: $ => $._signature,
    from: $ => prec.right(seq('from', names($.identifier))),
    with: $ => prec.right(seq('with', names($.path))),
    type_parameters: $ => seq(token.immediate('<'), list($.type_parameter), '>'),
    type_parameter: $ => choice(
      seq(field('name', $.identifier), optional(seq(':', $.path, repeat(seq('+', $.path))))),
      seq('comptime', field('name', $.identifier), ':', $._type)),
    parameters: $ => seq('(', optional(list($.parameter)), ')'),
    parameter: $ => seq(optional('comptime'), field('name', $.identifier), optional(seq(':', field('type', $._type)))),

    struct: $ => seq(optional($._front), 'struct', field('name', $.identifier), optional($.type_parameters), $._members),
    _members: $ => $._body_of_members,
    _body_of_members: $ => choice(seq(':', $._indent, repeat1($._member), $._dedent), seq('{', repeat1($._member), '}')),
    _member: $ => choice($.field, $.function),
    field: $ => seq(optional('pub'), field('name', $.identifier), ':', field('type', $._type), optional(seq('=', field('value', $._expression))), $._newline),

    enum: $ => seq(optional($._front), 'enum', field('name', $.identifier), optional($.type_parameters),
      choice(seq(':', $._indent, repeat1($.case), $._dedent), seq('{', repeat1($.case), '}'))),
    case: $ => seq(field('name', $.identifier), optional($.parameters), $._newline),

    contract: $ => seq(optional($._front), 'contract', field('name', $.identifier), optional($.type_parameters), $._signatures),
    _signatures: $ => choice(seq(':', $._indent, repeat1(seq($.signature, $._newline)), $._dedent), seq('{', repeat1(seq($.signature, $._newline)), '}')),
    extern: $ => seq(optional($._front), 'extern', $._text, choice($._signatures, seq($.signature, choice($._newline, $.block)))),
    constant: $ => seq(optional($._front), 'let', field('name', $.identifier), optional(seq(':', field('type', $._type))), '=', field('value', $._expression), $._newline),

    // ---- Types ----

    _type: $ => choice($.error_type, $._plain_type),
    _plain_type: $ => choice($.optional_type, $._base_type),
    error_type: $ => prec.right(1, seq($._plain_type, '!', $._type)),
    optional_type: $ => seq('?', $._base_type),
    _base_type: $ => choice($.view_type, $.any_type, $.list_type, $.tuple_type, $.function_type, $.named_type),
    view_type: $ => seq(choice('view', 'inout'), $._base_type),
    any_type: $ => seq('any', $.path),
    list_type: $ => seq('[', $._type, optional(seq(';', $._expression)), ']'),
    tuple_type: $ => seq('(', list($._type), ')'),
    function_type: $ => prec.right(1, seq('fn', '(', optional(list($._type)), ')', optional(seq('->', $._type)), optional($.with))),
    named_type: $ => prec.right(seq($.path, optional($.type_arguments))),
    type_arguments: $ => seq(token.immediate('<'), list(choice($._type, $.number)), '>'),

    // ---- Statements ----

    block: $ => choice(seq(':', $._indent, repeat1($._statement), $._dedent), seq('{', repeat1($._statement), '}')),
    _statement: $ => choice($.variable, $.region, $.parallel, $.if, $.while, $.for, $.return, $.break, $.continue, $.assignment, $.expression_statement),
    variable: $ => seq(choice('let', 'var'), field('name', $._names), optional(seq(':', field('type', $._type))), optional(seq('=', field('value', $._expression))), $._newline),
    _names: $ => choice($.identifier, $.names),
    names: $ => seq('(', list($.identifier), ')'),
    region: $ => seq('region', field('name', $.identifier), $.block),
    parallel: $ => seq('parallel', optional(seq('for', $._names, 'in', $._expression)), $.block),
    if: $ => prec.right(seq('if', field('condition', $._expression), $.block, optional($.else))),
    else: $ => seq('else', choice($.if, $.block)),
    while: $ => seq('while', field('condition', $._expression), $.block),
    for: $ => seq('for', field('name', $._names), 'in', field('value', $._expression), $.block),
    return: $ => seq('return', optional($._expression), $._newline),
    break: $ => seq('break', $._newline),
    continue: $ => seq('continue', $._newline),
    assignment: $ => seq(field('to', $._expression), choice('=', '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=', '<<=', '>>=', '+%=', '-%=', '*%='), field('value', $._expression), $._newline),
    expression_statement: $ => seq($._expression, $._newline),

    // ---- Expressions ----

    _expression: $ => choice($.identifier, $.number, $._text, $.true, $.false, $.none, $.match, $.catch, $.using, $.binary, $.range, $.unary,
      $.call, $.generic, $.index, $.member, $.struct_value, $.parenthesized, $.list, $.closure),
    true: _ => 'true',
    false: _ => 'false',
    none: _ => 'none',

    match: $ => seq('match', field('value', $._expression), choice(seq(':', $._indent, repeat1($.arm), $._dedent), seq('{', repeat1($.arm), '}'))),
    arm: $ => seq(names($._pattern), optional(seq('if', field('condition', $._expression))), choice(seq('->', $._expression, $._newline), $.block)),
    _pattern: $ => choice($.number, $._text, $.true, $.false, $.none, $.case_pattern),
    case_pattern: $ => seq($.path, optional(seq('(', list($.identifier), ')'))),

    catch: $ => prec.left(P.catch, choice(
      seq($._expression, 'catch', optional(seq('|', field('name', $.identifier), '|')), choice($._expression, $.block)),
      seq($._expression, '??', choice($._expression, $.early_return, 'break', 'continue')))),
    early_return: $ => prec.right(seq('return', optional($._expression))),
    using: $ => prec.left(P.using, seq($._expression, 'using', $._expression)),
    binary: $ => choice(
      ...[['or', P.or], ['and', P.and], ['==', P.compare], ['!=', P.compare], ['<', P.compare], ['<=', P.compare], ['>', P.compare], ['>=', P.compare],
        ['|', P.bit_or], ['^', P.bit_xor], ['&', P.bit_and], ['<<', P.shift], ['>>', P.shift], ['+', P.add], ['-', P.add], ['+%', P.add], ['-%', P.add],
        ['*', P.multiply], ['/', P.multiply], ['%', P.multiply], ['*%', P.multiply]]
        .map(([op, level]) => prec.left(level, seq(field('left', $._expression), field('operator', op), field('right', $._expression))))),
    range: $ => prec.left(P.range, seq($._expression, '..', $._expression)),
    unary: $ => prec(P.unary, seq(field('operator', choice('-', 'not', '~', 'try', 'view', 'inout', 'comptime')), $._expression)),

    call: $ => prec(P.postfix, seq(field('function', $._expression), alias($._call_arguments, $.arguments))),
    _call_arguments: $ => seq(token.immediate('('), optional(list($._argument)), ')'),
    arguments: $ => seq('(', optional(list($._argument)), ')'),
    _argument: $ => choice($._expression, $.named_argument),
    named_argument: $ => seq(field('name', $.identifier), '=', field('value', $._expression)),
    generic: $ => prec(P.postfix, seq($._expression, $.type_arguments)),
    index: $ => prec(P.postfix, seq(field('value', $._expression), token.immediate('['),
      choice($._expression, alias($._open_range, $.range)), ']')),
    _open_range: $ => choice(seq('..', optional($._expression)), prec.left(P.range, seq($._expression, '..'))),
    member: $ => prec(P.postfix, seq(field('value', $._expression), '.', field('name', $.identifier))),
    struct_value: $ => choice(
      prec(P.postfix, seq(field('type', $._expression), token.immediate('.{'), $._fields)),
      seq('.{', $._fields)),
    _fields: $ => seq(optional(list($.field_value)), '}'),
    field_value: $ => seq(field('name', $.identifier), ':', field('value', $._expression)),
    parenthesized: $ => seq('(', list($._argument), ')'),
    list: $ => seq('[', optional(list($._argument)), ']'),
    closure: $ => prec.right(seq('|', optional(list($.closure_parameter)), '|', choice($._expression, $.block))),
    closure_parameter: $ => seq(field('name', $.identifier), optional(seq(':', field('type', $._type)))),

    // ---- Words ----

    identifier: _ => /[A-Za-z_][A-Za-z0-9_]*/,
    number: _ => /0x[0-9a-fA-F_]+|0b[01_]+|[0-9][0-9_]*(\.[0-9][0-9_]*)?([eE][+-]?[0-9]+)?/,
    _text: $ => choice($.text, $.raw_text),
    raw_text: _ => token(prec(1, /r"[^"]*"/)),
    text: $ => seq('"', repeat(choice($._letters, $.escape, $.value)), token.immediate('"')),
    _letters: _ => token.immediate(prec(1, /[^"\\{}\n]+/)),
    escape: _ => token.immediate(prec(1, choice(/\\u\{[0-9a-fA-F]+\}/, /\\[^\n]/, '{{', '}}'))),
    value: $ => seq(token.immediate('{'), $._expression, '}'),
  },
});
