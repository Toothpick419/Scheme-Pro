#include "Expander.h"
#include "Exception.h"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Expander {
    using namespace Datum_Utility;

    namespace {
        constexpr int kMaxExpansionDepth = 1000;

        bool is_symbol(const Datum& d)
        {
            return d.getType() == Datum_Type::D_Symbol;
        }

        std::string sym_name(const Datum& d)
        {
            return std::static_pointer_cast<SymbolDatum>(d.base)->value;
        }

        bool is_symbol_named(const Datum& d, const std::string& name)
        {
            return is_symbol(d) && sym_name(d) == name;
        }

        Datum make_sym(const std::string& name)
        {
            return Datum(new SymbolDatum(name));
        }

        Datum make_pair(Datum car, Datum cdr)
        {
            return Datum(new PairDatum({std::move(car), std::move(cdr)}));
        }

        Datum make_list(const std::vector<Datum>& items, Datum tail = NilAccessor::nil_datum())
        {
            Datum result = std::move(tail);
            for (auto it = items.rbegin(); it != items.rend(); ++it) {
                result = make_pair(*it, std::move(result));
            }
            return result;
        }

        bool try_to_proper_list(const Datum& d, std::vector<Datum>& out)
        {
            out.clear();
            Datum current = d;
            while (current.getType() == Datum_Type::D_Pair) {
                auto pair = std::static_pointer_cast<PairDatum>(current.base);
                out.push_back(pair->value.first);
                current = pair->value.second;
            }
            return current.getType() == Datum_Type::D_NIL;
        }

        std::vector<Datum> require_proper_list(const Datum& d, const std::string& msg)
        {
            std::vector<Datum> out;
            if (!try_to_proper_list(d, out)) {
                throw SchemeException::Expander_Error(msg);
            }
            return out;
        }

        void collect_formals_names(const Datum& formals, std::unordered_set<std::string>& out)
        {
            if (is_symbol(formals)) {
                out.insert(sym_name(formals));
                return;
            }
            Datum current = formals;
            while (current.getType() == Datum_Type::D_Pair) {
                auto pair = std::static_pointer_cast<PairDatum>(current.base);
                if (is_symbol(pair->value.first)) {
                    out.insert(sym_name(pair->value.first));
                }
                current = pair->value.second;
            }
            if (is_symbol(current)) {
                out.insert(sym_name(current));
            }
        }

        bool datum_atom_equal(const Datum& a, const Datum& b)
        {
            if (a.getType() != b.getType()) return false;
            switch (a.getType()) {
                case Datum_Type::D_Boolean:
                    return std::static_pointer_cast<BooleanDatum>(a.base)->value ==
                           std::static_pointer_cast<BooleanDatum>(b.base)->value;
                case Datum_Type::D_Integer:
                    return std::static_pointer_cast<IntegerDatum>(a.base)->value ==
                           std::static_pointer_cast<IntegerDatum>(b.base)->value;
                case Datum_Type::D_Rational:
                    return std::static_pointer_cast<RationalNumberDatum>(a.base)->value ==
                           std::static_pointer_cast<RationalNumberDatum>(b.base)->value;
                case Datum_Type::D_Character:
                    return std::static_pointer_cast<CharacterDatum>(a.base)->value ==
                           std::static_pointer_cast<CharacterDatum>(b.base)->value;
                case Datum_Type::D_String:
                    return std::static_pointer_cast<StringDatum>(a.base)->value ==
                           std::static_pointer_cast<StringDatum>(b.base)->value;
                case Datum_Type::D_Symbol:
                    return sym_name(a) == sym_name(b);
                case Datum_Type::D_NIL:
                    return true;
                default:
                    return false;
            }
        }

        bool is_reserved_syntax_keyword(const std::string& name)
        {
            return name == "quote" || name == "if" || name == "begin" ||
                   name == "define" || name == "set!" || name == "lambda" ||
                   name == "let" || name == "letrec" || name == "cond" ||
                   name == "else" || name == "=>" || name == "and" || name == "or";
        }

        struct MatchValue {
            bool is_list = false;
            Datum atom{NilAccessor::nil_datum()};
            std::vector<MatchValue> items;

            static MatchValue make_atom(Datum d)
            {
                MatchValue v;
                v.is_list = false;
                v.atom = std::move(d);
                return v;
            }

            static MatchValue make_list(std::vector<MatchValue> list)
            {
                MatchValue v;
                v.is_list = true;
                v.items = std::move(list);
                return v;
            }
        };

        using MatchEnv = std::unordered_map<std::string, MatchValue>;

        struct SyntaxRule {
            Datum pattern{NilAccessor::nil_datum()};
            Datum template_datum{NilAccessor::nil_datum()};
            std::unordered_map<std::string, int> var_depths;
        };

        struct MacroDef {
            std::unordered_set<std::string> literals;
            std::vector<SyntaxRule> rules;
        };

        void collect_pattern_vars(const Datum& pat,
                                  const std::unordered_set<std::string>& literals,
                                  int depth,
                                  std::unordered_map<std::string, int>& var_depths,
                                  bool is_top_pattern = false)
        {
            if (is_symbol(pat)) {
                const std::string name = sym_name(pat);
                if (name == "_") return;
                if (name == "...") {
                    throw SchemeException::Expander_Error("Misplaced '...' in syntax-rules pattern");
                }
                if (literals.count(name)) return;
                if (!var_depths.emplace(name, depth).second) {
                    throw SchemeException::Expander_Error("Duplicate pattern variable: " + name);
                }
                return;
            }
            if (pat.getType() != Datum_Type::D_Pair) {
                return;
            }

            // Decompose list level to handle optional `elem ...`
            std::vector<Datum> elems;
            Datum current = pat;
            while (current.getType() == Datum_Type::D_Pair) {
                auto pair = std::static_pointer_cast<PairDatum>(current.base);
                elems.push_back(pair->value.first);
                current = pair->value.second;
            }
            Datum tail = current;

            size_t start = is_top_pattern ? 1 : 0; // top pattern's first element is macro keyword
            bool seen_ellipsis = false;
            for (size_t i = start; i < elems.size(); ++i) {
                if (is_symbol_named(elems[i], "...")) {
                    throw SchemeException::Expander_Error("Misplaced '...' in pattern");
                }
                if (i + 1 < elems.size() && is_symbol_named(elems[i + 1], "...")) {
                    if (seen_ellipsis) {
                        throw SchemeException::Expander_Error("Multiple '...' at the same pattern level");
                    }
                    seen_ellipsis = true;
                    collect_pattern_vars(elems[i], literals, depth + 1, var_depths, false);
                    ++i; // skip '...'
                } else {
                    collect_pattern_vars(elems[i], literals, depth, var_depths, false);
                }
            }
            if (tail.getType() != Datum_Type::D_NIL) {
                collect_pattern_vars(tail, literals, depth, var_depths, false);
            }
        }

        void collect_vars_in_subpattern(const Datum& pat,
                                        const std::unordered_set<std::string>& literals,
                                        std::unordered_set<std::string>& out)
        {
            if (is_symbol(pat)) {
                const std::string name = sym_name(pat);
                if (name != "_" && name != "..." && !literals.count(name)) {
                    out.insert(name);
                }
                return;
            }
            if (pat.getType() == Datum_Type::D_Pair) {
                auto pair = std::static_pointer_cast<PairDatum>(pat.base);
                collect_vars_in_subpattern(pair->value.first, literals, out);
                collect_vars_in_subpattern(pair->value.second, literals, out);
            }
        }

        bool match_pattern(const Datum& pat,
                           const Datum& input,
                           const std::unordered_set<std::string>& literals,
                           MatchEnv& env,
                           bool is_top_pattern = false)
        {
            if (is_symbol(pat)) {
                const std::string name = sym_name(pat);
                if (name == "_") return true;
                if (literals.count(name)) {
                    return is_symbol(input) && sym_name(input) == name;
                }
                env[name] = MatchValue::make_atom(input);
                return true;
            }

            if (pat.getType() != Datum_Type::D_Pair) {
                return datum_atom_equal(pat, input);
            }

            if (input.getType() != Datum_Type::D_Pair) {
                return false;
            }

            // Decompose pattern list level
            std::vector<Datum> pat_elems;
            Datum pcur = pat;
            while (pcur.getType() == Datum_Type::D_Pair) {
                auto pair = std::static_pointer_cast<PairDatum>(pcur.base);
                pat_elems.push_back(pair->value.first);
                pcur = pair->value.second;
            }
            Datum pat_tail = pcur;

            // Check if this level has an ellipsis
            int ellipsis_pos = -1;
            for (size_t i = is_top_pattern ? 1 : 0; i + 1 < pat_elems.size(); ++i) {
                if (is_symbol_named(pat_elems[i + 1], "...")) {
                    ellipsis_pos = static_cast<int>(i);
                    break;
                }
            }

            if (ellipsis_pos < 0) {
                // No ellipsis at this level: match car/cdr step by step
                Datum icur = input;
                for (size_t i = 0; i < pat_elems.size(); ++i) {
                    if (icur.getType() != Datum_Type::D_Pair) return false;
                    auto ipair = std::static_pointer_cast<PairDatum>(icur.base);
                    if (!(is_top_pattern && i == 0)) {
                        if (!match_pattern(pat_elems[i], ipair->value.first, literals, env, false)) {
                            return false;
                        }
                    }
                    icur = ipair->value.second;
                }
                return match_pattern(pat_tail, icur, literals, env, false);
            }

            // Has ellipsis at ellipsis_pos:
            // prefix: pat_elems[0 .. ellipsis_pos - 1]
            // repeated: pat_elems[ellipsis_pos]
            // suffix: pat_elems[ellipsis_pos + 2 .. pat_elems.size() - 1]
            // tail: pat_tail
            const size_t prefix_len = static_cast<size_t>(ellipsis_pos);
            const size_t suffix_start = prefix_len + 2;
            const size_t suffix_len = pat_elems.size() - suffix_start;

            // Decompose input list level
            std::vector<Datum> in_elems;
            Datum icur = input;
            while (icur.getType() == Datum_Type::D_Pair) {
                auto pair = std::static_pointer_cast<PairDatum>(icur.base);
                in_elems.push_back(pair->value.first);
                icur = pair->value.second;
            }
            Datum in_tail = icur;

            if (in_elems.size() < prefix_len + suffix_len) {
                return false;
            }

            // Match prefix
            for (size_t i = 0; i < prefix_len; ++i) {
                if (is_top_pattern && i == 0) continue;
                if (!match_pattern(pat_elems[i], in_elems[i], literals, env, false)) {
                    return false;
                }
            }

            // Match repeated middle elements
            const size_t rep_count = in_elems.size() - prefix_len - suffix_len;
            const Datum& rep_pat = pat_elems[prefix_len];
            std::unordered_set<std::string> rep_vars;
            collect_vars_in_subpattern(rep_pat, literals, rep_vars);

            std::unordered_map<std::string, std::vector<MatchValue>> grouped;
            for (const auto& v : rep_vars) {
                grouped[v].reserve(rep_count);
            }

            for (size_t k = 0; k < rep_count; ++k) {
                MatchEnv sub_env;
                if (!match_pattern(rep_pat, in_elems[prefix_len + k], literals, sub_env, false)) {
                    return false;
                }
                for (const auto& v : rep_vars) {
                    grouped[v].push_back(std::move(sub_env.at(v)));
                }
            }

            for (auto& [v, list] : grouped) {
                env[v] = MatchValue::make_list(std::move(list));
            }

            // Match suffix
            for (size_t j = 0; j < suffix_len; ++j) {
                if (!match_pattern(pat_elems[suffix_start + j],
                                   in_elems[prefix_len + rep_count + j],
                                   literals, env, false)) {
                    return false;
                }
            }

            // Match tail
            return match_pattern(pat_tail, in_tail, literals, env, false);
        }

        void collect_template_vars(const Datum& tmpl,
                                   const std::unordered_map<std::string, int>& var_depths,
                                   std::unordered_set<std::string>& out)
        {
            if (is_symbol(tmpl)) {
                const std::string name = sym_name(tmpl);
                auto it = var_depths.find(name);
                if (it != var_depths.end() && it->second > 0) {
                    out.insert(name);
                }
                return;
            }
            if (tmpl.getType() == Datum_Type::D_Pair) {
                auto pair = std::static_pointer_cast<PairDatum>(tmpl.base);
                collect_template_vars(pair->value.first, var_depths, out);
                collect_template_vars(pair->value.second, var_depths, out);
            }
        }
    }

    struct Expander::Impl {
        std::unordered_map<std::string, MacroDef> macros;
        std::unordered_map<std::string, std::string> aliases;
        bool in_definition_section = true;
        int gensym_counter = 0;

        std::string fresh_name(const std::string& base)
        {
            return base + "$m" + std::to_string(++gensym_counter);
        }

        Datum instantiate_template(const Datum& tmpl,
                                   const MatchEnv& match_env,
                                   const std::unordered_map<std::string, int>& var_depths,
                                   std::unordered_map<std::string, std::string>& rename_map,
                                   bool in_quote)
        {
            if (is_symbol(tmpl)) {
                const std::string name = sym_name(tmpl);
                if (name == "...") {
                    throw SchemeException::Expander_Error("Misplaced '...' in syntax-rules template");
                }
                auto depth_it = var_depths.find(name);
                if (depth_it != var_depths.end()) {
                    if (depth_it->second != 0) {
                        throw SchemeException::Expander_Error(
                            "Pattern variable used at wrong ellipsis depth: " + name);
                    }
                    const MatchValue& val = match_env.at(name);
                    if (val.is_list) {
                        throw SchemeException::Expander_Error(
                            "Pattern variable missing ellipsis in template: " + name);
                    }
                    return val.atom;
                }
                if (in_quote || is_reserved_syntax_keyword(name) || macros.count(name)) {
                    return tmpl;
                }
                auto rit = rename_map.find(name);
                if (rit == rename_map.end()) {
                    std::string unique = fresh_name(name);
                    aliases[unique] = name;
                    rit = rename_map.emplace(name, std::move(unique)).first;
                }
                return make_sym(rit->second);
            }

            if (tmpl.getType() != Datum_Type::D_Pair) {
                return tmpl;
            }

            // Preserve quote contents from hygienic renaming, while still substituting pattern vars
            auto first_pair = std::static_pointer_cast<PairDatum>(tmpl.base);
            if (!in_quote &&
                is_symbol_named(first_pair->value.first, "quote") &&
                var_depths.find("quote") == var_depths.end() &&
                first_pair->value.second.getType() == Datum_Type::D_Pair) {
                auto second_pair = std::static_pointer_cast<PairDatum>(first_pair->value.second.base);
                if (second_pair->value.second.getType() == Datum_Type::D_NIL) {
                    Datum quoted_body = instantiate_template(
                        second_pair->value.first, match_env, var_depths, rename_map, true);
                    return make_list({make_sym("quote"), std::move(quoted_body)});
                }
            }

            // Decompose template list level to expand `subtmpl ...`
            std::vector<Datum> elems;
            Datum cur = tmpl;
            while (cur.getType() == Datum_Type::D_Pair) {
                auto pair = std::static_pointer_cast<PairDatum>(cur.base);
                elems.push_back(pair->value.first);
                cur = pair->value.second;
            }
            Datum tail = cur;

            std::vector<Datum> expanded_elems;
            for (size_t i = 0; i < elems.size(); ++i) {
                if (is_symbol_named(elems[i], "...")) {
                    throw SchemeException::Expander_Error("Misplaced '...' in template");
                }
                if (i + 1 < elems.size() && is_symbol_named(elems[i + 1], "...")) {
                    const Datum& subtmpl = elems[i];
                    ++i; // consume '...'

                    std::unordered_set<std::string> driven_vars;
                    collect_template_vars(subtmpl, var_depths, driven_vars);
                    if (driven_vars.empty()) {
                        throw SchemeException::Expander_Error(
                            "Template ellipsis has no pattern variable to iterate over");
                    }

                    bool length_set = false;
                    size_t count = 0;
                    for (const auto& v : driven_vars) {
                        const MatchValue& mv = match_env.at(v);
                        if (!mv.is_list) {
                            throw SchemeException::Expander_Error("Too many ellipses for pattern variable: " + v);
                        }
                        if (!length_set) {
                            count = mv.items.size();
                            length_set = true;
                        } else if (mv.items.size() != count) {
                            throw SchemeException::Expander_Error("Mismatched ellipsis lengths in template");
                        }
                    }

                    std::unordered_map<std::string, int> sub_depths = var_depths;
                    for (const auto& v : driven_vars) {
                        sub_depths[v] -= 1;
                    }

                    for (size_t idx = 0; idx < count; ++idx) {
                        MatchEnv sub_env = match_env;
                        for (const auto& v : driven_vars) {
                            sub_env[v] = match_env.at(v).items[idx];
                        }
                        expanded_elems.push_back(
                            instantiate_template(subtmpl, sub_env, sub_depths, rename_map, in_quote));
                    }
                } else {
                    expanded_elems.push_back(
                        instantiate_template(elems[i], match_env, var_depths, rename_map, in_quote));
                }
            }

            Datum expanded_tail = instantiate_template(tail, match_env, var_depths, rename_map, in_quote);
            return make_list(expanded_elems, std::move(expanded_tail));
        }

        void define_macro(const Datum& datum)
        {
            if (!in_definition_section) {
                throw SchemeException::Expander_Error(
                    "define-syntax is only allowed before ordinary top-level expressions");
            }
            const std::vector<Datum> elems = require_proper_list(datum, "Malformed define-syntax");
            if (elems.size() != 3 || !is_symbol(elems[1])) {
                throw SchemeException::Expander_Error("define-syntax requires a symbol name and syntax-rules");
            }
            const std::string macro_name = sym_name(elems[1]);

            const std::vector<Datum> spec = require_proper_list(elems[2], "Malformed syntax-rules");
            if (spec.size() < 3 || !is_symbol_named(spec[0], "syntax-rules")) {
                throw SchemeException::Expander_Error("Expected (syntax-rules (literals...) rules...)");
            }

            MacroDef def;
            const std::vector<Datum> lit_list = require_proper_list(spec[1], "Malformed syntax-rules literals");
            for (const auto& lit : lit_list) {
                if (!is_symbol(lit)) {
                    throw SchemeException::Expander_Error("syntax-rules literal must be a symbol");
                }
                const std::string lname = sym_name(lit);
                if (lname == "..." || lname == "_") {
                    throw SchemeException::Expander_Error("Invalid syntax-rules literal: " + lname);
                }
                def.literals.insert(lname);
            }

            for (size_t i = 2; i < spec.size(); ++i) {
                const std::vector<Datum> rule_elems =
                    require_proper_list(spec[i], "Malformed syntax-rules clause");
                if (rule_elems.size() != 2) {
                    throw SchemeException::Expander_Error("Each syntax-rules clause must have pattern and template");
                }
                if (rule_elems[0].getType() != Datum_Type::D_Pair) {
                    throw SchemeException::Expander_Error("syntax-rules pattern must be a list/pair");
                }
                auto pat_pair = std::static_pointer_cast<PairDatum>(rule_elems[0].base);
                if (!is_symbol(pat_pair->value.first)) {
                    throw SchemeException::Expander_Error("syntax-rules pattern must begin with a symbol");
                }

                SyntaxRule rule;
                rule.pattern = rule_elems[0];
                rule.template_datum = rule_elems[1];
                collect_pattern_vars(rule.pattern, def.literals, 0, rule.var_depths, true);
                def.rules.push_back(std::move(rule));
            }

            macros[macro_name] = std::move(def);
        }

        Datum expand_let(const std::vector<Datum>& elems,
                         const std::unordered_set<std::string>& bound_locals,
                         int depth)
        {
            if (elems.size() < 3) {
                throw SchemeException::Expander_Error("let requires bindings and a non-empty body");
            }
            const std::vector<Datum> bindings = require_proper_list(elems[1], "Malformed let bindings");
            std::vector<Datum> param_syms;
            std::vector<Datum> init_exprs;
            std::unordered_set<std::string> seen;

            for (const auto& b : bindings) {
                const std::vector<Datum> pair = require_proper_list(b, "Malformed let binding");
                if (pair.size() != 2 || !is_symbol(pair[0])) {
                    throw SchemeException::Expander_Error("Each let binding must be (var init)");
                }
                const std::string vname = sym_name(pair[0]);
                if (!seen.insert(vname).second) {
                    throw SchemeException::Expander_Error("Duplicate binding in let: " + vname);
                }
                param_syms.push_back(pair[0]);
                init_exprs.push_back(pair[1]);
            }

            std::vector<Datum> lambda_form;
            lambda_form.push_back(make_sym("lambda"));
            lambda_form.push_back(make_list(param_syms));
            for (size_t i = 2; i < elems.size(); ++i) {
                lambda_form.push_back(elems[i]);
            }

            std::vector<Datum> call_form;
            call_form.push_back(make_list(lambda_form));
            for (const auto& init : init_exprs) {
                call_form.push_back(init);
            }
            return expand_expr(make_list(call_form), bound_locals, depth + 1);
        }

        Datum expand_letrec(const std::vector<Datum>& elems,
                            const std::unordered_set<std::string>& bound_locals,
                            int depth)
        {
            if (elems.size() < 3) {
                throw SchemeException::Expander_Error("letrec requires bindings and a non-empty body");
            }
            const std::vector<Datum> bindings = require_proper_list(elems[1], "Malformed letrec bindings");
            std::vector<Datum> placeholder_bindings;
            std::vector<Datum> set_forms;
            std::unordered_set<std::string> seen;

            for (const auto& b : bindings) {
                const std::vector<Datum> pair = require_proper_list(b, "Malformed letrec binding");
                if (pair.size() != 2 || !is_symbol(pair[0])) {
                    throw SchemeException::Expander_Error("Each letrec binding must be (var init)");
                }
                const std::string vname = sym_name(pair[0]);
                if (!seen.insert(vname).second) {
                    throw SchemeException::Expander_Error("Duplicate binding in letrec: " + vname);
                }
                placeholder_bindings.push_back(make_list({pair[0], Datum(new BooleanDatum(false))}));
                set_forms.push_back(make_list({make_sym("set!"), pair[0], pair[1]}));
            }

            std::vector<Datum> let_form;
            let_form.push_back(make_sym("let"));
            let_form.push_back(make_list(placeholder_bindings));
            for (auto& sf : set_forms) {
                let_form.push_back(std::move(sf));
            }
            for (size_t i = 2; i < elems.size(); ++i) {
                let_form.push_back(elems[i]);
            }
            return expand_expr(make_list(let_form), bound_locals, depth + 1);
        }

        Datum expand_cond_clauses(const std::vector<Datum>& elems,
                                  size_t idx,
                                  const std::unordered_set<std::string>& bound_locals,
                                  int depth)
        {
            if (idx >= elems.size()) {
                return make_list({make_sym("if"),
                                  Datum(new BooleanDatum(false)),
                                  Datum(new BooleanDatum(false))});
            }

            const std::vector<Datum> clause = require_proper_list(elems[idx], "Malformed cond clause");
            if (clause.empty()) {
                throw SchemeException::Expander_Error("Empty cond clause");
            }

            if (is_symbol_named(clause[0], "else")) {
                if (idx + 1 != elems.size()) {
                    throw SchemeException::Expander_Error("else must be the last cond clause");
                }
                if (clause.size() < 2) {
                    throw SchemeException::Expander_Error("else clause requires at least 1 expression");
                }
                std::vector<Datum> begin_form;
                begin_form.push_back(make_sym("begin"));
                for (size_t i = 1; i < clause.size(); ++i) {
                    begin_form.push_back(clause[i]);
                }
                return expand_expr(make_list(begin_form), bound_locals, depth + 1);
            }

            Datum rest_cond = expand_cond_clauses(elems, idx + 1, bound_locals, depth + 1);

            if (clause.size() == 1) {
                // Test-only clause: (let ((tmp test)) (if tmp tmp rest))
                const std::string tmp = fresh_name("cond_tmp");
                Datum let_form = make_list({
                    make_sym("let"),
                    make_list({make_list({make_sym(tmp), clause[0]})}),
                    make_list({make_sym("if"), make_sym(tmp), make_sym(tmp), std::move(rest_cond)})
                });
                return expand_expr(let_form, bound_locals, depth + 1);
            }

            if (is_symbol_named(clause[1], "=>")) {
                if (clause.size() != 3) {
                    throw SchemeException::Expander_Error("cond '=>' clause requires exactly 1 receiver expression");
                }
                const std::string tmp = fresh_name("cond_tmp");
                Datum let_form = make_list({
                    make_sym("let"),
                    make_list({make_list({make_sym(tmp), clause[0]})}),
                    make_list({make_sym("if"),
                               make_sym(tmp),
                               make_list({clause[2], make_sym(tmp)}),
                               std::move(rest_cond)})
                });
                return expand_expr(let_form, bound_locals, depth + 1);
            }

            std::vector<Datum> begin_form;
            begin_form.push_back(make_sym("begin"));
            for (size_t i = 1; i < clause.size(); ++i) {
                begin_form.push_back(clause[i]);
            }
            Datum if_form = make_list({
                make_sym("if"),
                clause[0],
                make_list(begin_form),
                std::move(rest_cond)
            });
            return expand_expr(if_form, bound_locals, depth + 1);
        }

        Datum expand_and(const std::vector<Datum>& elems,
                         size_t idx,
                         const std::unordered_set<std::string>& bound_locals,
                         int depth)
        {
            if (idx >= elems.size()) {
                return Datum(new BooleanDatum(true));
            }
            if (idx + 1 == elems.size()) {
                return expand_expr(elems[idx], bound_locals, depth + 1);
            }
            Datum rest = expand_and(elems, idx + 1, bound_locals, depth + 1);
            Datum if_form = make_list({
                make_sym("if"),
                elems[idx],
                std::move(rest),
                Datum(new BooleanDatum(false))
            });
            return expand_expr(if_form, bound_locals, depth + 1);
        }

        Datum expand_or(const std::vector<Datum>& elems,
                        size_t idx,
                        const std::unordered_set<std::string>& bound_locals,
                        int depth)
        {
            if (idx >= elems.size()) {
                return Datum(new BooleanDatum(false));
            }
            if (idx + 1 == elems.size()) {
                return expand_expr(elems[idx], bound_locals, depth + 1);
            }
            const std::string tmp = fresh_name("or_tmp");
            Datum rest = expand_or(elems, idx + 1, bound_locals, depth + 1);
            Datum let_form = make_list({
                make_sym("let"),
                make_list({make_list({make_sym(tmp), elems[idx]})}),
                make_list({make_sym("if"), make_sym(tmp), make_sym(tmp), std::move(rest)})
            });
            return expand_expr(let_form, bound_locals, depth + 1);
        }

        Datum expand_expr(const Datum& datum,
                          const std::unordered_set<std::string>& bound_locals,
                          int depth)
        {
            if (depth > kMaxExpansionDepth) {
                throw SchemeException::Infinite_Loop("Macro expansion depth exceeded");
            }
            if (datum.getType() != Datum_Type::D_Pair) {
                return datum;
            }

            auto head_pair = std::static_pointer_cast<PairDatum>(datum.base);
            if (is_symbol(head_pair->value.first)) {
                const std::string head = sym_name(head_pair->value.first);

                if (head == "define-syntax") {
                    throw SchemeException::Expander_Error("define-syntax is only allowed at top level");
                }

                // Check user-defined macros first (unless shadowed by a local binding)
                if (!bound_locals.count(head)) {
                    auto mit = macros.find(head);
                    if (mit != macros.end()) {
                        const MacroDef& macro = mit->second;
                        for (const auto& rule : macro.rules) {
                            MatchEnv match_env;
                            if (match_pattern(rule.pattern, datum, macro.literals, match_env, true)) {
                                std::unordered_map<std::string, std::string> rename_map;
                                Datum expanded = instantiate_template(
                                    rule.template_datum, match_env, rule.var_depths, rename_map, false);
                                return expand_expr(expanded, bound_locals, depth + 1);
                            }
                        }
                        throw SchemeException::Expander_Error("No matching syntax-rules clause for macro: " + head);
                    }
                }

                // Core special forms
                if (head == "quote") {
                    return datum;
                }

                std::vector<Datum> elems;
                if (!try_to_proper_list(datum, elems)) {
                    return datum; // Let Analyzer report improper application error
                }

                if (!bound_locals.count(head)) {
                    if (head == "let") return expand_let(elems, bound_locals, depth);
                    if (head == "letrec") return expand_letrec(elems, bound_locals, depth);
                    if (head == "cond") return expand_cond_clauses(elems, 1, bound_locals, depth);
                    if (head == "and") return expand_and(elems, 1, bound_locals, depth);
                    if (head == "or") return expand_or(elems, 1, bound_locals, depth);
                }

                if (head == "lambda") {
                    if (elems.size() < 3) return datum;
                    auto inner_bound = bound_locals;
                    collect_formals_names(elems[1], inner_bound);
                    std::vector<Datum> result;
                    result.push_back(elems[0]);
                    result.push_back(elems[1]);
                    for (size_t i = 2; i < elems.size(); ++i) {
                        result.push_back(expand_expr(elems[i], inner_bound, depth + 1));
                    }
                    return make_list(result);
                }

                if (head == "define") {
                    if (elems.size() < 3) return datum;
                    std::vector<Datum> result;
                    result.push_back(elems[0]);
                    result.push_back(elems[1]);
                    auto inner_bound = bound_locals;
                    if (elems[1].getType() == Datum_Type::D_Pair) {
                        auto sig = std::static_pointer_cast<PairDatum>(elems[1].base);
                        collect_formals_names(sig->value.second, inner_bound);
                    }
                    for (size_t i = 2; i < elems.size(); ++i) {
                        result.push_back(expand_expr(elems[i], inner_bound, depth + 1));
                    }
                    return make_list(result);
                }

                if (head == "set!") {
                    if (elems.size() != 3) return datum;
                    return make_list({elems[0], elems[1], expand_expr(elems[2], bound_locals, depth + 1)});
                }

                if (head == "if" || head == "begin") {
                    std::vector<Datum> result;
                    result.push_back(elems[0]);
                    for (size_t i = 1; i < elems.size(); ++i) {
                        result.push_back(expand_expr(elems[i], bound_locals, depth + 1));
                    }
                    return make_list(result);
                }
            }

            // General call form: expand operator and all operands
            std::vector<Datum> elems;
            if (!try_to_proper_list(datum, elems)) {
                return datum;
            }
            std::vector<Datum> result;
            result.reserve(elems.size());
            for (const auto& elem : elems) {
                result.push_back(expand_expr(elem, bound_locals, depth + 1));
            }
            return make_list(result);
        }
    };

    Expander::Expander() : impl_(std::make_unique<Impl>()) {}
    Expander::~Expander() = default;
    Expander::Expander(Expander&&) noexcept = default;
    Expander& Expander::operator=(Expander&&) noexcept = default;

    std::optional<Datum_Utility::Datum>
    Expander::expand_top_level(const Datum_Utility::Datum& datum)
    {
        if (datum.getType() == Datum_Type::D_Pair) {
            auto pair = std::static_pointer_cast<PairDatum>(datum.base);
            if (is_symbol_named(pair->value.first, "define-syntax")) {
                impl_->define_macro(datum);
                return std::nullopt;
            }
            if (!is_symbol_named(pair->value.first, "define")) {
                impl_->in_definition_section = false;
            }
        } else {
            impl_->in_definition_section = false;
        }

        std::unordered_set<std::string> bound_locals;
        return impl_->expand_expr(datum, bound_locals, 0);
    }

    void Expander::register_aliases(Frame::CompileEnv& env) const
    {
        for (const auto& [introduced, original] : impl_->aliases) {
            env.add_alias(introduced, original);
        }
    }
}
