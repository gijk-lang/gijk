#include "frontend/ast.hpp"

#include <array>

namespace gijk {
namespace {

// In the order of NodeKind.
constexpr std::array kKindNames = std::to_array<std::string_view>({
    "None", "Error", "File", "Import", "Fn", "Struct",
    "Enum", "Contract", "Extern", "Const", "Attributes", "Attribute",
    "FnSig", "Generics", "GenericParam", "Params", "Param", "From",
    "With", "Members", "Field", "Cases", "Case", "Signatures",
    "Name", "Path", "OptionalType", "ErrorType", "ViewType", "InoutType",
    "AnyType", "SliceType", "ArrayType", "TupleType", "FnType", "Types",
    "NamedType", "TypeArgs", "Block", "Let", "Var", "Names",
    "Region", "Parallel", "ParallelFor", "If", "While", "For",
    "Match", "Arm", "Patterns", "CasePattern", "Return", "Break",
    "Continue", "Assign", "Using", "Coalesce", "Catch", "Range",
    "Binary", "Unary", "Generic", "Call", "NamedArg", "Index",
    "Member", "StructValue", "Init", "Paren", "Tuple", "Array",
    "Closure", "Number", "Literal", "RawText", "Text", "TextPart",
});
static_assert(kKindNames.size() == static_cast<std::size_t>(NodeKind::TextPart) + 1);

// The tree does not say what is written here, so the text of the file does.
bool is_leaf_with_text(NodeKind k) {
    return k == NodeKind::Name || k == NodeKind::Number || k == NodeKind::RawText || k == NodeKind::TextPart;
}

std::string_view text_of(const Ast& ast, std::string_view text, NodeIdx node) {
    const Span s = ast.span(node);
    return text.substr(s.start, s.end - s.start);
}

std::string_view op_text(Tok op) {
    switch (op) {
    case Tok::KwNot: return "not";
    case Tok::KwTry: return "try";
    case Tok::KwView: return "view";
    case Tok::KwInout: return "inout";
    case Tok::KwComptime: return "comptime";
    case Tok::KwTrue: return "true";
    case Tok::KwFalse: return "false";
    case Tok::KwNone: return "none";
    default: return operator_text(op);
    }
}

void dump_to(std::string& out, const Ast& ast, std::string_view text, NodeIdx node) {
    const NodeKind kind = ast.kind(node);
    if (kind == NodeKind::None) {
        out += '-';
        return;
    }
    out += '(';
    out += kind_name(kind);
    if (ast.has(node, flag::Pub)) out += " pub";
    if (ast.has(node, flag::Comptime)) out += " comptime";
    if (ast.has(node, flag::Parens)) out += " ()";
    if (is_leaf_with_text(kind)) {
        out += ' ';
        out += text_of(ast, text, node);
    } else if (kind == NodeKind::Binary || kind == NodeKind::Unary || kind == NodeKind::Assign ||
               kind == NodeKind::Literal) {
        out += ' ';
        out += op_text(ast.op(node));
    }
    for (const NodeIdx child : ast.children(node)) {
        out += ' ';
        dump_to(out, ast, text, child);
    }
    out += ')';
}

bool same(const Ast& a, std::string_view a_text, NodeIdx x, const Ast& b, std::string_view b_text, NodeIdx y) {
    if (a.kind(x) != b.kind(y) || a.flags(x) != b.flags(y) || a.data(x) != b.data(y)) return false;
    if (is_leaf_with_text(a.kind(x)) && text_of(a, a_text, x) != text_of(b, b_text, y)) return false;
    const auto left = a.children(x), right = b.children(y);
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i)
        if (!same(a, a_text, left[i], b, b_text, right[i])) return false;
    return true;
}

} // namespace

std::string_view kind_name(NodeKind kind) { return kKindNames[static_cast<std::size_t>(kind)]; }

std::string_view operator_text(Tok op) {
    switch (op) {
    case Tok::Plus: return "+";
    case Tok::Minus: return "-";
    case Tok::Star: return "*";
    case Tok::Slash: return "/";
    case Tok::Percent: return "%";
    case Tok::PlusWrap: return "+%";
    case Tok::MinusWrap: return "-%";
    case Tok::StarWrap: return "*%";
    case Tok::ShiftLeft: return "<<";
    case Tok::ShiftRight: return ">>";
    case Tok::Amp: return "&";
    case Tok::Pipe: return "|";
    case Tok::Caret: return "^";
    case Tok::Tilde: return "~";
    case Tok::EqualEqual: return "==";
    case Tok::BangEqual: return "!=";
    case Tok::Less: return "<";
    case Tok::LessEqual: return "<=";
    case Tok::Greater: return ">";
    case Tok::GreaterEqual: return ">=";
    case Tok::KwAnd: return "and";
    case Tok::KwOr: return "or";
    case Tok::Equal: return "=";
    case Tok::PlusEqual: return "+=";
    case Tok::MinusEqual: return "-=";
    case Tok::StarEqual: return "*=";
    case Tok::SlashEqual: return "/=";
    case Tok::PercentEqual: return "%=";
    case Tok::PlusWrapEqual: return "+%=";
    case Tok::MinusWrapEqual: return "-%=";
    case Tok::StarWrapEqual: return "*%=";
    case Tok::ShiftLeftEqual: return "<<=";
    case Tok::ShiftRightEqual: return ">>=";
    case Tok::AmpEqual: return "&=";
    case Tok::PipeEqual: return "|=";
    case Tok::CaretEqual: return "^=";
    default: return "";
    }
}

std::string dump(const Ast& ast, std::string_view text, NodeIdx node) {
    std::string out;
    dump_to(out, ast, text, node);
    return out;
}

bool same_tree(const Ast& a, std::string_view a_text, const Ast& b, std::string_view b_text) {
    return same(a, a_text, a.root, b, b_text, b.root);
}

} // namespace gijk
