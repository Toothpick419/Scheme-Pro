#include "Evaluator.h"
#include "Analyzer.h"
#include "Exception.h"

#include <cstdint>
#include <iostream>
#include <limits>
#include <numeric>
#include <ostream>
#include <stdexcept>
#include <utility>

namespace {
    using namespace Datum_Utility;
    using namespace Evaluator;

    struct ExactRat {
        int64_t num;
        int64_t den; // always > 0
    };

    bool is_truthy(const Datum& value)
    {
        if (value.getType() == Datum_Type::D_Boolean) {
            return std::static_pointer_cast<BooleanDatum>(value.base)->value;
        }
        return true;
    }

    Datum make_bool(bool v)
    {
        return Datum(new BooleanDatum(v));
    }

    Datum make_void()
    {
        return Datum(new VoidDatum());
    }

    Datum make_pair(Datum car, Datum cdr)
    {
        return Datum(new PairDatum({std::move(car), std::move(cdr)}));
    }

    void check_arity_exact(const std::string& name, const std::vector<Datum>& args, size_t expected)
    {
        if (args.size() != expected) {
            throw SchemeException::Evaluator_Error(
                name + ": expected " + std::to_string(expected) + " argument(s), got " + std::to_string(args.size()));
        }
    }

    void check_arity_min(const std::string& name, const std::vector<Datum>& args, size_t min_expected)
    {
        if (args.size() < min_expected) {
            throw SchemeException::Evaluator_Error(
                name + ": expected at least " + std::to_string(min_expected) + " argument(s)");
        }
    }

    ExactRat to_rat(const Datum& d, const std::string& op)
    {
        if (d.getType() == Datum_Type::D_Integer) {
            return {static_cast<int64_t>(std::static_pointer_cast<IntegerDatum>(d.base)->value), 1};
        }
        if (d.getType() == Datum_Type::D_Rational) {
            const auto& p = std::static_pointer_cast<RationalNumberDatum>(d.base)->value;
            return {static_cast<int64_t>(p.first), static_cast<int64_t>(p.second)};
        }
        throw SchemeException::Unexpected_Type(op + ": expected a number");
    }

    ExactRat reduce_rat(__int128 num, __int128 den)
    {
        if (den == 0) {
            throw SchemeException::Evaluator_Error("Division by zero");
        }
        if (den < 0) {
            num = -num;
            den = -den;
        }
        if (num == 0) {
            return {0, 1};
        }
        __int128 abs_num = num < 0 ? -num : num;
        __int128 a = abs_num;
        __int128 b = den;
        while (b != 0) {
            __int128 t = a % b;
            a = b;
            b = t;
        }
        num /= a;
        den /= a;

        constexpr __int128 int_min = std::numeric_limits<int>::min();
        constexpr __int128 int_max = std::numeric_limits<int>::max();
        if (num < int_min || num > int_max || den < 1 || den > int_max) {
            throw SchemeException::Evaluator_Error("Numeric overflow");
        }
        return {static_cast<int64_t>(num), static_cast<int64_t>(den)};
    }

    Datum from_rat(const ExactRat& r)
    {
        ExactRat reduced = reduce_rat(r.num, r.den);
        if (reduced.den == 1) {
            return Datum(new IntegerDatum(static_cast<int>(reduced.num)));
        }
        return Datum(new RationalNumberDatum({static_cast<int>(reduced.num), static_cast<int>(reduced.den)}));
    }

    ExactRat rat_add(const ExactRat& a, const ExactRat& b)
    {
        __int128 num = static_cast<__int128>(a.num) * b.den + static_cast<__int128>(b.num) * a.den;
        __int128 den = static_cast<__int128>(a.den) * b.den;
        return reduce_rat(num, den);
    }

    ExactRat rat_sub(const ExactRat& a, const ExactRat& b)
    {
        __int128 num = static_cast<__int128>(a.num) * b.den - static_cast<__int128>(b.num) * a.den;
        __int128 den = static_cast<__int128>(a.den) * b.den;
        return reduce_rat(num, den);
    }

    ExactRat rat_mul(const ExactRat& a, const ExactRat& b)
    {
        __int128 num = static_cast<__int128>(a.num) * b.num;
        __int128 den = static_cast<__int128>(a.den) * b.den;
        return reduce_rat(num, den);
    }

    ExactRat rat_div(const ExactRat& a, const ExactRat& b)
    {
        if (b.num == 0) {
            throw SchemeException::Evaluator_Error("Division by zero");
        }
        __int128 num = static_cast<__int128>(a.num) * b.den;
        __int128 den = static_cast<__int128>(a.den) * b.num;
        return reduce_rat(num, den);
    }

    int rat_cmp(const ExactRat& a, const ExactRat& b)
    {
        __int128 lhs = static_cast<__int128>(a.num) * b.den;
        __int128 rhs = static_cast<__int128>(b.num) * a.den;
        if (lhs < rhs) return -1;
        if (lhs > rhs) return 1;
        return 0;
    }

    bool is_number(const Datum& d)
    {
        return d.getType() == Datum_Type::D_Integer || d.getType() == Datum_Type::D_Rational;
    }

    bool is_equal(const Datum& a, const Datum& b)
    {
        if (is_number(a) && is_number(b)) {
            return rat_cmp(to_rat(a, "equal?"), to_rat(b, "equal?")) == 0;
        }
        if (a.getType() != b.getType()) {
            return false;
        }
        switch (a.getType()) {
            case Datum_Type::D_Boolean:
                return std::static_pointer_cast<BooleanDatum>(a.base)->value ==
                       std::static_pointer_cast<BooleanDatum>(b.base)->value;
            case Datum_Type::D_Character:
                return std::static_pointer_cast<CharacterDatum>(a.base)->value ==
                       std::static_pointer_cast<CharacterDatum>(b.base)->value;
            case Datum_Type::D_String:
                return std::static_pointer_cast<StringDatum>(a.base)->value ==
                       std::static_pointer_cast<StringDatum>(b.base)->value;
            case Datum_Type::D_Symbol:
                return std::static_pointer_cast<SymbolDatum>(a.base)->value ==
                       std::static_pointer_cast<SymbolDatum>(b.base)->value;
            case Datum_Type::D_NIL:
                return true;
            case Datum_Type::D_Pair: {
                auto pa = std::static_pointer_cast<PairDatum>(a.base);
                auto pb = std::static_pointer_cast<PairDatum>(b.base);
                return is_equal(pa->value.first, pb->value.first) &&
                       is_equal(pa->value.second, pb->value.second);
            }
            default:
                return a.base == b.base;
        }
    }

    Datum resolve_trampoline(EvalResult current)
    {
        while (true) {
            if (auto* value = std::get_if<Datum>(&current.result)) {
                return std::move(*value);
            }
            TailCall call = std::move(std::get<TailCall>(current.result));
            if (call.procedure.getType() != Datum_Type::D_Primitive &&
                call.procedure.getType() != Datum_Type::D_Closure) {
                throw SchemeException::Unexpected_Type("Attempted to call a non-procedure");
            }
            auto proc = std::static_pointer_cast<ProcedureDatum>(call.procedure.base);
            current = proc->apply(call.arguments, *call.environment);
        }
    }
}

namespace Evaluator {
    EvalResult::EvalResult(Datum value) : result(std::move(value)) {}
    EvalResult::EvalResult(TailCall call) : result(std::move(call)) {}
    EvalResult EvalResult::tail_call(Datum procedure, std::vector<Datum> arguments,
                                     std::shared_ptr<Env> environment)
    {
        return TailCall{std::move(procedure), std::move(arguments), std::move(environment)};
    }

    ProcedureDatum::ProcedureDatum(Datum_Type type) : DatumBase(type) {}
    void ProcedureDatum::write(std::ostream& output) const { output << "#<procedure>"; }

    PrimitiveProcedure::PrimitiveProcedure(
        std::string name, std::function<Datum(const std::vector<Datum>&)> function)
        : ProcedureDatum(Datum_Type::D_Primitive), name(std::move(name)),
          function(std::move(function)) {}

    EvalResult PrimitiveProcedure::apply(const std::vector<Datum>& arguments, Env&) const
    {
        return EvalResult(function(arguments));
    }

    ClosureProcedure::ClosureProcedure(std::vector<std::string> parameters,
                                       std::optional<std::string> rest_parameter,
                                       std::vector<ASTNode> body,
                                       std::shared_ptr<Env> captured_environment)
        : ProcedureDatum(Datum_Type::D_Closure), parameters(std::move(parameters)),
          rest_parameter(std::move(rest_parameter)), body(std::move(body)),
          captured_environment(std::move(captured_environment)) {}

    EvalResult ClosureProcedure::apply(const std::vector<Datum>& arguments, Env&) const
    {
        if (!rest_parameter) {
            if (arguments.size() != parameters.size()) {
                throw SchemeException::Evaluator_Error("Wrong number of arguments in procedure call");
            }
        } else {
            if (arguments.size() < parameters.size()) {
                throw SchemeException::Evaluator_Error("Too few arguments in variadic procedure call");
            }
        }

        auto call_env = std::make_shared<Env>(captured_environment);
        for (size_t i = 0; i < parameters.size(); ++i) {
            call_env->add(arguments[i]);
        }
        if (rest_parameter) {
            Datum rest_list = NilAccessor::nil_datum();
            for (size_t i = arguments.size(); i > parameters.size(); --i) {
                rest_list = make_pair(arguments[i - 1], std::move(rest_list));
            }
            call_env->add(std::move(rest_list));
        }

        for (size_t i = 0; i + 1 < body.size(); ++i) {
            (void)Evaluator::evaluate(*body[i].get(), *call_env, false);
        }
        return body.back()->eval(*call_env, true);
    }

    Datum evaluate(const ASTNodeBase& node, Env& environment, bool tail_position)
    {
        return resolve_trampoline(node.eval(environment, tail_position));
    }

    Datum apply(const Datum& procedure, const std::vector<Datum>& arguments, Env& environment)
    {
        if (procedure.getType() != Datum_Type::D_Primitive &&
            procedure.getType() != Datum_Type::D_Closure) {
            throw SchemeException::Unexpected_Type("Attempted to call a non-procedure");
        }
        auto proc = std::static_pointer_cast<ProcedureDatum>(procedure.base);
        return resolve_trampoline(proc->apply(arguments, environment));
    }

    std::shared_ptr<Env> make_global_environment(CompileEnv& compile_env)
    {
        auto global_env = std::make_shared<Env>();

        auto install = [&](const std::string& name, std::function<Datum(const std::vector<Datum>&)> fn) {
            compile_env.add(name);
            global_env->add(Datum(new PrimitiveProcedure(name, std::move(fn))));
        };

        install("+", [](const std::vector<Datum>& args) -> Datum {
            ExactRat acc{0, 1};
            for (const auto& arg : args) {
                acc = rat_add(acc, to_rat(arg, "+"));
            }
            return from_rat(acc);
        });

        install("*", [](const std::vector<Datum>& args) -> Datum {
            ExactRat acc{1, 1};
            for (const auto& arg : args) {
                acc = rat_mul(acc, to_rat(arg, "*"));
            }
            return from_rat(acc);
        });

        install("-", [](const std::vector<Datum>& args) -> Datum {
            check_arity_min("-", args, 1);
            ExactRat first = to_rat(args[0], "-");
            if (args.size() == 1) {
                return from_rat(reduce_rat(-static_cast<__int128>(first.num), first.den));
            }
            ExactRat acc = first;
            for (size_t i = 1; i < args.size(); ++i) {
                acc = rat_sub(acc, to_rat(args[i], "-"));
            }
            return from_rat(acc);
        });

        install("/", [](const std::vector<Datum>& args) -> Datum {
            check_arity_min("/", args, 1);
            ExactRat first = to_rat(args[0], "/");
            if (args.size() == 1) {
                return from_rat(rat_div({1, 1}, first));
            }
            ExactRat acc = first;
            for (size_t i = 1; i < args.size(); ++i) {
                acc = rat_div(acc, to_rat(args[i], "/"));
            }
            return from_rat(acc);
        });

        auto make_cmp = [](const std::string& name, auto pred) {
            return [name, pred](const std::vector<Datum>& args) -> Datum {
                check_arity_min(name, args, 2);
                ExactRat prev = to_rat(args[0], name);
                for (size_t i = 1; i < args.size(); ++i) {
                    ExactRat curr = to_rat(args[i], name);
                    if (!pred(rat_cmp(prev, curr))) {
                        for (size_t j = i + 1; j < args.size(); ++j) {
                            (void)to_rat(args[j], name);
                        }
                        return make_bool(false);
                    }
                    prev = curr;
                }
                return make_bool(true);
            };
        };

        install("=", make_cmp("=", [](int c) { return c == 0; }));
        install("<", make_cmp("<", [](int c) { return c < 0; }));
        install(">", make_cmp(">", [](int c) { return c > 0; }));
        install("<=", make_cmp("<=", [](int c) { return c <= 0; }));
        install(">=", make_cmp(">=", [](int c) { return c >= 0; }));

        install("cons", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("cons", args, 2);
            return make_pair(args[0], args[1]);
        });

        install("car", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("car", args, 1);
            if (args[0].getType() != Datum_Type::D_Pair) {
                throw SchemeException::Unexpected_Type("car: expected a pair");
            }
            return std::static_pointer_cast<PairDatum>(args[0].base)->value.first;
        });

        install("cdr", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("cdr", args, 1);
            if (args[0].getType() != Datum_Type::D_Pair) {
                throw SchemeException::Unexpected_Type("cdr: expected a pair");
            }
            return std::static_pointer_cast<PairDatum>(args[0].base)->value.second;
        });

        install("list", [](const std::vector<Datum>& args) -> Datum {
            Datum list = NilAccessor::nil_datum();
            for (auto it = args.rbegin(); it != args.rend(); ++it) {
                list = make_pair(*it, std::move(list));
            }
            return list;
        });

        install("pair?", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("pair?", args, 1);
            return make_bool(args[0].getType() == Datum_Type::D_Pair);
        });

        install("null?", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("null?", args, 1);
            return make_bool(args[0].getType() == Datum_Type::D_NIL);
        });

        install("list?", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("list?", args, 1);
            Datum current = args[0];
            while (current.getType() == Datum_Type::D_Pair) {
                current = std::static_pointer_cast<PairDatum>(current.base)->value.second;
            }
            return make_bool(current.getType() == Datum_Type::D_NIL);
        });

        install("not", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("not", args, 1);
            return make_bool(!is_truthy(args[0]));
        });

        install("boolean?", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("boolean?", args, 1);
            return make_bool(args[0].getType() == Datum_Type::D_Boolean);
        });

        install("number?", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("number?", args, 1);
            return make_bool(is_number(args[0]));
        });

        install("symbol?", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("symbol?", args, 1);
            return make_bool(args[0].getType() == Datum_Type::D_Symbol);
        });

        install("eq?", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("eq?", args, 2);
            const Datum& a = args[0];
            const Datum& b = args[1];
            if (a.getType() != b.getType()) {
                return make_bool(false);
            }
            switch (a.getType()) {
                case Datum_Type::D_Integer:
                    return make_bool(std::static_pointer_cast<IntegerDatum>(a.base)->value ==
                                     std::static_pointer_cast<IntegerDatum>(b.base)->value);
                case Datum_Type::D_Boolean:
                    return make_bool(std::static_pointer_cast<BooleanDatum>(a.base)->value ==
                                     std::static_pointer_cast<BooleanDatum>(b.base)->value);
                case Datum_Type::D_Symbol:
                    return make_bool(std::static_pointer_cast<SymbolDatum>(a.base)->value ==
                                     std::static_pointer_cast<SymbolDatum>(b.base)->value);
                case Datum_Type::D_NIL:
                    return make_bool(true);
                default:
                    return make_bool(a.base == b.base);
            }
        });

        install("equal?", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("equal?", args, 2);
            return make_bool(is_equal(args[0], args[1]));
        });

        install("write", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("write", args, 1);
            args[0].base->write(std::cout);
            return make_void();
        });

        install("newline", [](const std::vector<Datum>& args) -> Datum {
            check_arity_exact("newline", args, 0);
            std::cout << '\n';
            return make_void();
        });

        return global_env;
    }
}

namespace AST {
    Evaluator::EvalResult LiteralNode::eval(Frame::Env&, bool) const
    {
        return Evaluator::EvalResult(value);
    }

    Evaluator::EvalResult QuoteNode::eval(Frame::Env&, bool) const
    {
        return Evaluator::EvalResult(value);
    }

    Evaluator::EvalResult VariableNode::eval(Frame::Env& env, bool) const
    {
        return Evaluator::EvalResult(env.get(depth, index));
    }

    Evaluator::EvalResult IfNode::eval(Frame::Env& env, bool tail_position) const
    {
        Datum cond_val = Evaluator::evaluate(*condition.get(), env, false);
        if (is_truthy(cond_val)) {
            return consequent->eval(env, tail_position);
        }
        if (alternative) {
            return (*alternative)->eval(env, tail_position);
        }
        return Evaluator::EvalResult(make_void());
    }

    Evaluator::EvalResult BeginNode::eval(Frame::Env& env, bool tail_position) const
    {
        for (size_t i = 0; i + 1 < expressions.size(); ++i) {
            (void)Evaluator::evaluate(*expressions[i].get(), env, false);
        }
        return expressions.back()->eval(env, tail_position);
    }

    Evaluator::EvalResult DefineNode::eval(Frame::Env& env, bool) const
    {
        Datum val = Evaluator::evaluate(*value.get(), env, false);
        while (env.values.size() <= static_cast<size_t>(index)) {
            env.add(make_void());
        }
        env.set(0, index, std::move(val));
        return Evaluator::EvalResult(make_void());
    }

    Evaluator::EvalResult SetNode::eval(Frame::Env& env, bool) const
    {
        Datum val = Evaluator::evaluate(*value.get(), env, false);
        env.set(depth, index, std::move(val));
        return Evaluator::EvalResult(make_void());
    }

    Evaluator::EvalResult LambdaNode::eval(Frame::Env& env, bool) const
    {
        return Evaluator::EvalResult(Datum_Utility::Datum(new Evaluator::ClosureProcedure(
            parameters, rest_parameter, body, env.shared_from_this())));
    }

    Evaluator::EvalResult CallNode::eval(Frame::Env& env, bool tail_position) const
    {
        Datum proc = Evaluator::evaluate(*callee.get(), env, false);
        std::vector<Datum_Utility::Datum> arg_values;
        arg_values.reserve(arguments.size());
        for (const auto& arg : arguments) {
            arg_values.push_back(Evaluator::evaluate(*arg.get(), env, false));
        }
        if (tail_position) {
            return Evaluator::EvalResult::tail_call(
                std::move(proc), std::move(arg_values), env.shared_from_this());
        }
        return Evaluator::EvalResult(Evaluator::apply(proc, arg_values, env));
    }
}
