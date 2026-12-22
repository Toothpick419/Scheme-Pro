#include "Analyzer.h"
#include "Exception.h"

#include <algorithm>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace AST {
    ASTNode::ASTNode(ASTNodeBase* value) : root(value) {}
    ASTNode::ASTNode(std::shared_ptr<ASTNodeBase> value) : root(std::move(value)) {}
    ASTNodeBase* ASTNode::operator->() const { return root.get(); }
    ASTNodeBase& ASTNode::operator*() const { return *root; }
    ASTNodeBase* ASTNode::get() const { return root.get(); }
}

namespace Analyzer {
    namespace {
        using namespace Datum_Utility;
        using namespace AST;

        std::string get_symbol_name(const Datum& datum)
        {
            return std::static_pointer_cast<SymbolDatum>(datum.base)->value;
        }

        std::vector<Datum> to_proper_list(const Datum& datum)
        {
            std::vector<Datum> elements;
            Datum current = datum;
            while (current.getType() == Datum_Type::D_Pair) {
                auto pair = std::static_pointer_cast<PairDatum>(current.base);
                elements.push_back(pair->value.first);
                current = pair->value.second;
            }
            if (current.getType() != Datum_Type::D_NIL) {
                throw SchemeException::Incorrect_Form("Expected a proper list");
            }
            return elements;
        }

        struct ParsedFormals {
            std::vector<std::string> parameters;
            std::optional<std::string> rest_parameter;
        };

        ParsedFormals parse_formals(const Datum& formals)
        {
            ParsedFormals result;
            std::unordered_set<std::string> seen;

            if (formals.getType() == Datum_Type::D_Symbol) {
                result.rest_parameter = get_symbol_name(formals);
                return result;
            }
            if (formals.getType() == Datum_Type::D_NIL) {
                return result;
            }
            if (formals.getType() != Datum_Type::D_Pair) {
                throw SchemeException::Incorrect_Form("Invalid parameter list");
            }

            Datum current = formals;
            while (current.getType() == Datum_Type::D_Pair) {
                auto pair = std::static_pointer_cast<PairDatum>(current.base);
                if (pair->value.first.getType() != Datum_Type::D_Symbol) {
                    throw SchemeException::Incorrect_Form("Lambda parameter must be a symbol");
                }
                const std::string name = get_symbol_name(pair->value.first);
                if (!seen.insert(name).second) {
                    throw SchemeException::Incorrect_Form("Duplicate parameter name: " + name);
                }
                result.parameters.push_back(name);
                current = pair->value.second;
            }

            if (current.getType() == Datum_Type::D_Symbol) {
                const std::string rest_name = get_symbol_name(current);
                if (!seen.insert(rest_name).second) {
                    throw SchemeException::Incorrect_Form("Duplicate rest parameter name: " + rest_name);
                }
                result.rest_parameter = rest_name;
            } else if (current.getType() != Datum_Type::D_NIL) {
                throw SchemeException::Incorrect_Form("Invalid dotted parameter list");
            }

            return result;
        }

        ASTNode analyze_lambda_parts(const Datum& formals_datum,
                                     const std::vector<Datum>& elements,
                                     size_t body_start,
                                     Frame::CompileEnv& env)
        {
            if (body_start >= elements.size()) {
                throw SchemeException::Incorrect_Form("Lambda body cannot be empty");
            }
            ParsedFormals parsed = parse_formals(formals_datum);
            std::vector<std::string> all_locals = parsed.parameters;
            if (parsed.rest_parameter) {
                all_locals.push_back(*parsed.rest_parameter);
            }

            Frame::CompileEnv child_env(&env, all_locals);
            std::vector<ASTNode> body;
            body.reserve(elements.size() - body_start);
            for (size_t i = body_start; i < elements.size(); ++i) {
                body.push_back(analyze(elements[i], child_env));
            }
            return ASTNode(new LambdaNode(
                std::move(parsed.parameters),
                std::move(parsed.rest_parameter),
                std::move(body)));
        }

        bool is_defined_in_current_frame(const Frame::CompileEnv& env, const std::string& name)
        {
            return std::find(env.local_vars.begin(), env.local_vars.end(), name) != env.local_vars.end();
        }
    }

    AST::ASTNode analyze(const Datum_Utility::Datum& datum, Frame::CompileEnv& env)
    {
        using namespace Datum_Utility;
        using namespace AST;

        switch (datum.getType()) {
            case Datum_Type::D_Boolean:
            case Datum_Type::D_Integer:
            case Datum_Type::D_Rational:
            case Datum_Type::D_Character:
            case Datum_Type::D_String:
                return ASTNode(new LiteralNode(datum));

            case Datum_Type::D_Symbol: {
                const std::string name = get_symbol_name(datum);
                const auto [depth, index] = env.resolve(name);
                if (depth < 0) {
                    throw SchemeException::Analyzer_Error("Unbound variable: " + name);
                }
                return ASTNode(new VariableNode(depth, index));
            }

            case Datum_Type::D_NIL:
                throw SchemeException::Incorrect_Form("Empty list () is not a valid expression");

            case Datum_Type::D_Pair:
                break;

            default:
                throw SchemeException::Analyzer_Error("Unsupported datum in analyzer");
        }

        const std::vector<Datum> elements = to_proper_list(datum);
        if (elements.empty()) {
            throw SchemeException::Incorrect_Form("Empty expression");
        }

        if (elements[0].getType() == Datum_Type::D_Symbol) {
            const std::string keyword = get_symbol_name(elements[0]);

            if (keyword == "quote") {
                if (elements.size() != 2) {
                    throw SchemeException::Incorrect_Form("quote requires exactly 1 argument");
                }
                return ASTNode(new QuoteNode(elements[1]));
            }

            if (keyword == "if") {
                if (elements.size() != 3 && elements.size() != 4) {
                    throw SchemeException::Incorrect_Form("if requires 2 or 3 arguments");
                }
                ASTNode cond = analyze(elements[1], env);
                ASTNode cons = analyze(elements[2], env);
                std::optional<ASTNode> alt;
                if (elements.size() == 4) {
                    alt = analyze(elements[3], env);
                }
                return ASTNode(new IfNode(std::move(cond), std::move(cons), std::move(alt)));
            }

            if (keyword == "begin") {
                if (elements.size() < 2) {
                    throw SchemeException::Incorrect_Form("begin requires at least 1 expression");
                }
                std::vector<ASTNode> exprs;
                exprs.reserve(elements.size() - 1);
                for (size_t i = 1; i < elements.size(); ++i) {
                    exprs.push_back(analyze(elements[i], env));
                }
                return ASTNode(new BeginNode(std::move(exprs)));
            }

            if (keyword == "set!") {
                if (elements.size() != 3) {
                    throw SchemeException::Incorrect_Form("set! requires exactly 2 arguments");
                }
                if (elements[1].getType() != Datum_Type::D_Symbol) {
                    throw SchemeException::Incorrect_Form("set! target must be a symbol");
                }
                const std::string name = get_symbol_name(elements[1]);
                const auto [depth, index] = env.resolve(name);
                if (depth < 0) {
                    throw SchemeException::Analyzer_Error("Unbound variable in set!: " + name);
                }
                ASTNode value = analyze(elements[2], env);
                return ASTNode(new SetNode(depth, index, std::move(value)));
            }

            if (keyword == "lambda") {
                if (elements.size() < 3) {
                    throw SchemeException::Incorrect_Form("lambda requires formals and a non-empty body");
                }
                return analyze_lambda_parts(elements[1], elements, 2, env);
            }

            if (keyword == "define") {
                if (!env.is_global()) {
                    throw SchemeException::Incorrect_Form("define is only allowed at top level");
                }
                if (elements.size() < 3) {
                    throw SchemeException::Incorrect_Form("define requires a target and a value");
                }

                if (elements[1].getType() == Datum_Type::D_Symbol) {
                    if (elements.size() != 3) {
                        throw SchemeException::Incorrect_Form("variable define requires exactly 2 arguments");
                    }
                    const std::string name = get_symbol_name(elements[1]);
                    if (is_defined_in_current_frame(env, name)) {
                        throw SchemeException::Double_Definition("Duplicate global definition: " + name);
                    }
                    const auto [depth, index] = env.add(name);
                    (void)depth;
                    try {
                        ASTNode value = analyze(elements[2], env);
                        return ASTNode(new DefineNode(index, std::move(value)));
                    } catch (...) {
                        env.remove_last();
                        throw;
                    }
                }

                if (elements[1].getType() == Datum_Type::D_Pair) {
                    auto sig = std::static_pointer_cast<PairDatum>(elements[1].base);
                    if (sig->value.first.getType() != Datum_Type::D_Symbol) {
                        throw SchemeException::Incorrect_Form("Function define name must be a symbol");
                    }
                    const std::string name = get_symbol_name(sig->value.first);
                    if (is_defined_in_current_frame(env, name)) {
                        throw SchemeException::Double_Definition("Duplicate global definition: " + name);
                    }
                    const auto [depth, index] = env.add(name);
                    (void)depth;
                    try {
                        ASTNode lambda_node = analyze_lambda_parts(sig->value.second, elements, 2, env);
                        return ASTNode(new DefineNode(index, std::move(lambda_node)));
                    } catch (...) {
                        env.remove_last();
                        throw;
                    }
                }

                throw SchemeException::Incorrect_Form("Invalid define target");
            }
        }

        ASTNode callee = analyze(elements[0], env);
        std::vector<ASTNode> args;
        args.reserve(elements.size() - 1);
        for (size_t i = 1; i < elements.size(); ++i) {
            args.push_back(analyze(elements[i], env));
        }
        return ASTNode(new CallNode(std::move(callee), std::move(args)));
    }
}
