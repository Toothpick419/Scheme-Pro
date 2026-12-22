#ifndef SCHEME_PRO_ANALYZER_H
#define SCHEME_PRO_ANALYZER_H

#include "Datum.h"
#include "Evaluator.h"
#include "Frame.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace AST
{
    class ASTNodeBase
    {
    public:
        virtual ~ASTNodeBase() = default;
        virtual Evaluator::EvalResult eval(Frame::Env &, bool tail_position) const = 0;
    };

    class ASTNode
    {
    public:
        std::shared_ptr<ASTNodeBase> root;
        ASTNode(ASTNodeBase *);
        explicit ASTNode(std::shared_ptr<ASTNodeBase>);
        ASTNodeBase *operator->() const;
        ASTNodeBase &operator*() const;
        [[nodiscard]] ASTNodeBase *get() const;
    };

    struct LiteralNode : ASTNodeBase
    {
        Datum_Utility::Datum value;
        explicit LiteralNode(Datum_Utility::Datum v) : value(std::move(v)) {}
        Evaluator::EvalResult eval(Frame::Env &, bool tail_position) const override;
    };

    struct QuoteNode : ASTNodeBase
    {
        Datum_Utility::Datum value;
        explicit QuoteNode(Datum_Utility::Datum v) : value(std::move(v)) {}
        Evaluator::EvalResult eval(Frame::Env &, bool tail_position) const override;
    };

    struct VariableNode : ASTNodeBase
    {
        int depth;
        int index;
        VariableNode(int d, int i) : depth(d), index(i) {}
        Evaluator::EvalResult eval(Frame::Env &, bool tail_position) const override;
    };

    struct IfNode : ASTNodeBase
    {
        ASTNode condition;
        ASTNode consequent;
        std::optional<ASTNode> alternative;
        IfNode(ASTNode cond, ASTNode cons, std::optional<ASTNode> alt)
            : condition(std::move(cond)),
              consequent(std::move(cons)),
              alternative(std::move(alt)) {}
        Evaluator::EvalResult eval(Frame::Env &, bool tail_position) const override;
    };

    struct BeginNode : ASTNodeBase
    {
        std::vector<ASTNode> expressions;
        explicit BeginNode(std::vector<ASTNode> exprs) : expressions(std::move(exprs)) {}
        Evaluator::EvalResult eval(Frame::Env &, bool tail_position) const override;
    };

    struct DefineNode : ASTNodeBase
    {
        int index;
        ASTNode value;
        DefineNode(int i, ASTNode v) : index(i), value(std::move(v)) {}
        Evaluator::EvalResult eval(Frame::Env &, bool tail_position) const override;
    };

    struct SetNode : ASTNodeBase
    {
        int depth;
        int index;
        ASTNode value;
        SetNode(int d, int i, ASTNode v) : depth(d), index(i), value(std::move(v)) {}
        Evaluator::EvalResult eval(Frame::Env &, bool tail_position) const override;
    };

    struct LambdaNode : ASTNodeBase
    {
        std::vector<std::string> parameters;
        std::optional<std::string> rest_parameter;
        std::vector<ASTNode> body;
        LambdaNode(std::vector<std::string> params,
                   std::optional<std::string> rest,
                   std::vector<ASTNode> body_exprs)
            : parameters(std::move(params)),
              rest_parameter(std::move(rest)),
              body(std::move(body_exprs)) {}
        Evaluator::EvalResult eval(Frame::Env &, bool tail_position) const override;
    };

    struct CallNode : ASTNodeBase
    {
        ASTNode callee;
        std::vector<ASTNode> arguments;
        CallNode(ASTNode fn, std::vector<ASTNode> args)
            : callee(std::move(fn)), arguments(std::move(args)) {}
        Evaluator::EvalResult eval(Frame::Env &, bool tail_position) const override;
    };
}

namespace Analyzer
{
    AST::ASTNode analyze(const Datum_Utility::Datum &, Frame::CompileEnv &);
}

#endif
