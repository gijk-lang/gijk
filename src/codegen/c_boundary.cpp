#include "codegen/c_boundary.hpp"

#include "sema/exports.hpp"

#include <set>
#include <vector>

namespace gijk::c {
namespace {

class Boundary {
public:
    Boundary(Types& c, Program& program, const SourceManager& sources, const Interner& names, const FnDecl& f, const std::string& give_back)
        : c_(c), program_(program), types_(program.types), sources_(sources), names_(names), f_(f), name_(names.text(f.name)), give_back_(give_back) {}

    CFunction run(const std::string& inner) {
        std::vector<std::string> own; // before any name that is made up here
        for (const ParamDecl& p : f_.params) own.push_back(fresh(std::string(names_.text(p.name))));
        for (std::size_t i = 0; i < own.size(); ++i) parameter(f_.params[i], own[i]);
        apart();
        result();
        call(inner);

        const Module& m = program_.modules[f_.module];
        const Span at = m.ast.span(f_.node);
        std::string params;
        for (const std::string& p : params_) params += (params.empty() ? "" : ", ") + p;
        const std::string signature = declare(returns_, name_) + '(' + (params.empty() ? "void" : params) + ')';
        CFunction out;
        std::string notes = c_.comments_above(f_.module, at.start, 0);
        if (!notes.empty() && !notes_.empty()) notes += "//\n";
        for (const std::string& n : notes_) notes += "// " + n + '\n';
        out.prototype = notes + signature + ";\n\n";
        out.code = "#line " + std::to_string(own_line()) + ' ' + quoted(sources_.file(at.file).name()) + "\nGIJK_EXPORT " + signature + " {\n";
        for (const std::string& line : lines_) out.code += "    " + line + '\n';
        out.code += "}\n\n";
        out.gives_memory = gives_memory_;
        return out;
    }

private:
    struct Memory { // what an argument points at
        std::string name, pointer, size;
        bool changes;
    };

    void line(const std::string& text) { lines_.push_back(text); }
    std::string fresh(const std::string& wish) {
        std::string name = safe_name(wish);
        for (int i = 2; c_.is_global(name) || !taken_.insert(name).second; ++i) name = wish + '_' + std::to_string(i);
        return name;
    }
    std::string for_message(const std::string& param) const { return quoted(name_) + ", " + quoted(param) + ", " + here(); }
    std::uint32_t own_line() const { // the one with `pub fn`, below the attributes
        const Ast& tree = program_.modules[f_.module].ast;
        const Span at = tree.span(tree.child(f_.node, 1));
        return sources_.file(at.file).line_of(at.start);
    }
    std::string here() const { return "__FILE__, " + std::to_string(own_line()); }
    static std::string size_of(const std::string& type) { return "sizeof(" + type + ')'; }

    void check_valid(TypeId t, const std::string& place, const std::string& shown) {
        if (c_.can_be_invalid(t)) line("gijk_check_valid(" + c_.valid(t, place) + ", " + for_message(shown) + ");");
    }

    void parameter(const ParamDecl& p, const std::string& x) {
        const std::string shown(names_.text(p.name));
        const TypeId t = p.type;
        switch (parameter_form(program_, t)) {
        case CForm::Plain:
            c_.put_in_header(t);
            params_.push_back(declare(c_.type(t), x));
            if (t != type::Bool) check_valid(t, x, shown); // C itself makes a bool 0 or 1 when it passes one
            values_.push_back(x);
            return;
        case CForm::Handle:
            params_.push_back("uint64_t " + x);
            values_.push_back("gijk_handle_from_c(" + x + ')');
            return;
        case CForm::Text: {
            const std::string len = fresh(shown + "_len");
            params_.push_back("const char *" + x);
            params_.push_back("size_t " + len);
            const std::string value = fresh(shown + "_text");
            line("const GijkStr " + value + " = gijk_text_from_c(" + x + ", " + len + ", " + for_message(shown) + ");");
            memory_.push_back({shown, x, len, false});
            values_.push_back(value);
            return;
        }
        case CForm::Slice: {
            const TypeId slice = types_.arg(t), item = types_.arg(slice);
            const bool changes = types_.kind(t) == TypeKind::Inout;
            const std::string len = fresh(shown + "_len"), of = c_.type(item);
            c_.put_in_header(item);
            params_.push_back((changes ? "" : "const ") + declare(of, '*' + x));
            params_.push_back("size_t " + len);
            line("gijk_check_array(" + x + ", " + len + ", " + size_of(of) + ", alignof(" + of + "), " + for_message(shown) + ");");
            const std::string value = fresh(shown + "_slice");
            line("const " + c_.type(slice) + ' ' + value + " = {" + (changes ? "" : '(' + declare(of, "*") + ')') + x + ", " + len + "};");
            check_valid(slice, value, shown);
            memory_.push_back({shown, x, len + " * " + size_of(of), changes});
            values_.push_back(value);
            return;
        }
        default: {
            const TypeId to = types_.arg(t);
            const bool changes = types_.kind(t) == TypeKind::Inout;
            const std::string of = c_.type(to);
            c_.put_in_header(to);
            params_.push_back((changes ? "" : "const ") + declare(of, '*' + x));
            line("gijk_check_pointer(" + x + ", alignof(" + of + "), " + for_message(shown) + ");");
            check_valid(to, '*' + x, shown);
            memory_.push_back({shown, x, size_of(of), changes});
            values_.push_back(x);
        }
        }
    }

    // Gijk code relies on it: the memory of an `inout` argument is reached in no other way.
    void apart() {
        for (std::size_t i = 0; i < memory_.size(); ++i)
            for (std::size_t j = 0; j < memory_.size(); ++j) {
                if (i == j || !memory_[i].changes || (memory_[j].changes && j < i)) continue;
                const Memory &a = memory_[i], &b = memory_[j];
                line("gijk_check_apart(" + a.pointer + ", " + a.size + ", " + b.pointer + ", " + b.size + ", " + quoted(name_) + ", " + quoted(a.name) + ", " +
                     quoted(" and `" + b.name + "`, and it changes `" + a.name + '`') + ", " + here() + ");");
            }
    }

    std::string out_pointer(const std::string& type, const std::string& wish) { // a place where the function writes
        const std::string x = fresh(wish);
        params_.push_back(declare(type, '*' + x));
        line("gijk_check_pointer(" + x + ", alignof(" + type + "), " + for_message(x) + ");");
        return x;
    }

    void result() {
        const bool optional = types_.kind(f_.result) == TypeKind::Optional, fails = f_.error != type::None;
        good_ = optional ? types_.arg(f_.result) : f_.result;
        form_ = result_form(program_, good_);
        const bool direct = !optional && !fails; // the C function returns the value itself
        std::string type;
        switch (form_) {
        case CForm::Void: break;
        case CForm::Plain: c_.put_in_header(good_); type = c_.type(good_); break;
        case CForm::Handle: type = "uint64_t"; break;
        case CForm::Text: type = "const char *"; break;
        case CForm::OwnedText: type = "char *"; break;
        case CForm::Slice: item_ = types_.arg(types_.arg(good_)); break;
        default: item_ = types_.arg(good_); break;
        }
        if (item_ != type::None) {
            c_.put_in_header(item_);
            type = (form_ == CForm::Slice ? "const " : "") + declare(c_.type(item_), "*");
        }
        value_type_ = type;
        returns_ = direct ? (type.empty() ? "void" : type) : fails ? "int32_t" : "bool";
        if (!direct && !type.empty()) to_ = out_pointer(type, "result");
        const bool counted = form_ == CForm::Text || form_ == CForm::Slice || form_ == CForm::OwnedText || form_ == CForm::OwnedList;
        if (counted) len_ = out_pointer("size_t", (to_.empty() ? "result" : to_) + "_len");
        notes(optional, fails, counted);
    }

    void notes(bool optional, bool fails, bool counted) {
        const std::string sets = to_.empty() ? "" : " and sets *" + to_ + (counted ? " and *" + len_ : "");
        const std::string rest = to_.empty() ? "." : ". Then *" + to_ + " does not change.";
        if (optional) {
            notes_.push_back("Returns true" + sets + " when there is a result.");
            notes_.push_back("Returns false when there is none" + rest);
        }
        if (fails) {
            if (types_.kind(f_.error) == TypeKind::Enum) {
                if (program_.is_plain_enum(f_.error)) c_.put_in_header(f_.error);
                else c_.put_cases_in_header(f_.error);
                const std::uint32_t last = static_cast<std::uint32_t>(program_.enums[types_.data(f_.error)].cases.size()) - 1;
                const std::string first_name = c_.case_name(f_.error, 0), last_name = c_.case_name(f_.error, last);
                notes_.push_back("Returns 0" + sets + " when it works.");
                notes_.push_back("Returns " + first_name + (last == 0 ? "" : " or another number up to " + last_name) + " when it fails" + rest);
            } else {
                notes_.push_back("Returns 0" + sets + " when it works.");
                notes_.push_back("Returns 1 when it fails" + rest);
            }
        }
        const std::string it = to_.empty() ? "The result" : '*' + to_;
        if (form_ == CForm::OwnedText || form_ == CForm::OwnedList) {
            gives_memory_ = true;
            notes_.push_back(it + " belongs to you. Free it with " + give_back_ + ".");
            if (form_ == CForm::OwnedText) notes_.push_back("It is UTF-8 with a zero byte after its *" + len_ + " bytes.");
        } else if (form_ == CForm::Text || form_ == CForm::Slice) {
            std::string from;
            for (const std::uint32_t i : looked_at(program_, f_)) from += (from.empty() ? "" : " or ") + std::string(names_.text(f_.params[i].name));
            if (from.empty()) notes_.push_back(it + " is a part of the program. It stays as it is, so do not free it.");
            else notes_.push_back(it + " points into the memory of " + from + ". Do not free it, and do not use it after that memory changes or goes away.");
            if (form_ == CForm::Text) notes_.push_back("It is UTF-8 and *" + len_ + " bytes long, without a zero byte at its end.");
        }
    }

    void call(const std::string& inner) {
        std::string args;
        for (const std::string& v : values_) args += (args.empty() ? "" : ", ") + v;
        const std::string all = inner + '(' + args + ')';
        const bool optional = types_.kind(f_.result) == TypeKind::Optional, fails = f_.error != type::None;
        if (!optional && !fails) {
            if (form_ == CForm::Void) return line(all + ';');
            if (form_ == CForm::Plain) return line("return " + all + ';');
            const std::string out = fresh("out");
            line(declare(c_.type(f_.result), out) + " = " + all + ';');
            switch (form_) {
            case CForm::Handle: return line("return gijk_handle_to_c(" + out + ");");
            case CForm::Text: line('*' + len_ + " = " + out + ".len;"); return line("return " + out + ".data;");
            case CForm::Slice: line('*' + len_ + " = " + out + ".len;"); return line("return " + out + ".items;");
            default: break;
            }
            const std::string given = owned(out);
            return line("return " + given + ';');
        }
        const TypeId whole = fails ? types_.make(TypeKind::Result, {f_.result, f_.error}) : f_.result;
        const std::string out = fresh("out");
        line(declare(c_.type(whole), out) + " = " + all + ';');
        if (fails) {
            line("if (!" + out + ".ok) {");
            const bool numbered = types_.kind(f_.error) == TypeKind::Enum;
            if (numbered) line("    const int32_t status = (int32_t)" + c_.tag(f_.error, out + ".error") + ';');
            if (c_.needs_drop(f_.error)) line("    " + c_.drop(f_.error, out + ".error"));
            line(numbered ? "    return status;" : "    return 1;");
            line("}");
        } else {
            line("if (!" + out + ".has) return false;");
        }
        store(out + ".value");
        line(fails ? "return 0;" : "return true;");
    }

    std::string owned(const std::string& value) {
        const bool text = form_ == CForm::OwnedText;
        const std::string given = fresh("given"), size = value + ".len" + (text ? "" : " * " + size_of(c_.type(item_)));
        line(declare(value_type_, given) + " = gijk_give(" + value + (text ? ".data, " : ".items, ") + size + ", " + here() + ");");
        line('*' + len_ + " = " + value + ".len;");
        line(c_.drop(good_, value));
        return given;
    }
    void store(const std::string& value) {
        const std::string start = '*' + to_ + " = ", counts = '*' + len_ + " = " + value + ".len;";
        switch (form_) {
        case CForm::Void: return;
        case CForm::Plain: return line(start + value + ';');
        case CForm::Handle: return line(start + "gijk_handle_to_c(" + value + ");");
        case CForm::Text: line(counts); return line(start + value + ".data;");
        case CForm::Slice: line(counts); return line(start + value + ".items;");
        default: {
            const std::string given = owned(value);
            line(start + given + ';');
        }
        }
    }

    Types& c_;
    Program& program_;
    TypeTable& types_;
    const SourceManager& sources_;
    const Interner& names_;
    const FnDecl& f_;
    const std::string name_;
    const std::string& give_back_;

    std::set<std::string> taken_;
    std::vector<std::string> params_, values_, lines_, notes_;
    std::vector<Memory> memory_;
    std::string returns_, value_type_, to_, len_;
    TypeId good_ = type::Void, item_ = type::None;
    CForm form_ = CForm::Void;
    bool gives_memory_ = false;
};

} // namespace

CFunction export_function(Types& c, Program& program, const SourceManager& sources, const Interner& names, const FnDecl& f,
                          const std::string& inner, const std::string& give_back) {
    return Boundary(c, program, sources, names, f, give_back).run(inner);
}

} // namespace gijk::c
