// Bonus Selection: Option A (Proper Tail Recursion) + Option D (Git Commit History)

#include "Analyzer.h"
#include "Evaluator.h"
#include "Exception.h"
#include "Expander.h"
#include "Reader.h"

#include <cctype>
#include <cstdio>
#include <iostream>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {
    bool skip_trivia(Reader::CharStream& input)
    {
        while (input.peek() != -1) {
            const int ch = input.peek();
            if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
                input.get();
            } else if (ch == ';') {
                while (input.peek() != -1 && input.get() != '\n') {}
            } else {
                return true;
            }
        }
        return false;
    }
}

int main()
{
    const bool interactive =
#ifdef _WIN32
        _isatty(_fileno(stdin)) != 0;
#else
        isatty(fileno(stdin)) != 0;
#endif

    Frame::CompileEnv compile_environment;
    std::shared_ptr<Frame::Env> runtime_environment =
        Evaluator::make_global_environment(compile_environment);
    Expander::Expander expander;
    Reader::CharStream input(std::cin);

    while (true) {
        if (interactive) {
            std::cout << "scheme> " << std::flush;
        }
        if (!skip_trivia(input)) {
            break;
        }

        try {
            Datum_Utility::Datum source = Reader::read_datum(input);
            auto expanded = expander.expand_top_level(source);
            if (!expanded) {
                continue;
            }
            expander.register_aliases(compile_environment);
            AST::ASTNode ast = Analyzer::analyze(*expanded, compile_environment);
            Datum_Utility::Datum value =
                Evaluator::evaluate(*ast.get(), *runtime_environment, true);
            if (value.getType() != Datum_Utility::Datum_Type::D_Void) {
                value.base->write(std::cout);
                std::cout << '\n';
            }
        } catch (const SchemeException::Reader_Error& err) {
            std::cerr << "Error: " << err.what() << '\n';
            while (input.peek() != -1 && input.get() != '\n') {}
        } catch (const std::exception& err) {
            std::cerr << "Error: " << err.what() << '\n';
        }
    }

    return 0;
}
