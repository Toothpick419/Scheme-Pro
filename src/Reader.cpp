#include "Reader.h"
#include "Exception.h"

#include <stdexcept>
#include <cctype>
#include <cstdint>
#include <limits>
#include <numeric>
#include <vector>

namespace Lexer
{
    bool validSymbol(const std::string &symbol)
    {
        if (symbol.empty())
            return false;
        if (symbol.size() == 1 && CharSets::is_peculiar_identifier(symbol[0]))
            return true;
        if (symbol == "...")
            return true;
        if (!CharSets::is_initial(symbol[0]))
            return false;
        for (size_t i = 1; i < symbol.size(); ++i)
        {

            if (!(CharSets::is_initial(symbol[i]) || CharSets::is_special_subsequent(symbol[i]) || CharSets::is_digit(symbol[i])))
                return false;
        }
        return true;
    }

    bool CharSets::is_digit(char ch)
    {
        return ch >= '0' && ch <= '9';
    }

    bool CharSets::is_hex_digit(char ch)
    {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
    }

    bool CharSets::is_initial(char ch)
    {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || std::string("!$%&*/:<=>?^_~").find(ch) != std::string::npos;
    }

    bool CharSets::is_special_subsequent(char ch)
    {
        return std::string("-+.@").find(ch) != std::string::npos;
    }

    bool CharSets::is_peculiar_identifier(char ch)
    {
        return std::string("+-").find(ch) != std::string::npos;
    }

    bool CharSets::is_delimiter(char ch)
    {
        return std::isspace(static_cast<unsigned char>(ch)) != 0 || ch == '(' || ch == ')' || ch == '"' || ch == ';';
    }

    bool digit_check(size_t radix, char ch)
    {
        if (radix == 2)
        {
            return ch == '0' || ch == '1';
        }
        else if (radix == 8)
        {
            return ch >= '0' && ch <= '7';
        }
        else if (radix == 10)
        {
            return CharSets::is_digit(ch);
        }
        else if (radix == 16)
        {
            return CharSets::is_hex_digit(ch);
        }
        return false;
    }

    namespace
    {
        int digital_value(char ch)
        {
            if (ch >= '0' && ch <= '9')
            {
                return ch - '0';
            }
            if (ch >= 'a' && ch <= 'f')
            {
                return ch - 'a' + 10;
            }
            if (ch >= 'A' && ch <= 'F')
            {
                return ch - 'A' + 10;
            }
            return -1;
        }
        std::optional<int64_t> parse_uint(const std::string &text, size_t start, size_t end, size_t radix, int64_t max_val)
        {
            if (start >= end)
                return std::nullopt;
            int64_t acc = 0;
            for (size_t i = start; i < end; ++i)
            {
                if (!digit_check(radix, text[i]))
                {
                    return std::nullopt;
                }
                int d = digital_value(text[i]);
                if (acc > (max_val - d) / static_cast<int64_t>(radix))
                    return std::nullopt;
                acc = acc * static_cast<int64_t>(radix) + d;
            }
            return acc;
        }
    }

    std::optional<std::variant<int, std::pair<int, int>>>
    validNumber(const std::string &number)
    {
        if (number.empty())
            return std::nullopt;
        size_t pos = 0;
        size_t radix = 10;
        if (number[pos] == '#')
        {
            if (number.size() < 2)
                return std::nullopt;
            switch (number[pos + 1])
            {
            case 'b':
                radix = 2;
                break;
            case 'o':
                radix = 8;
                break;
            case 'd':
                radix = 10;
                break;
            case 'x':
                radix = 16;
                break;
            default:
                return std::nullopt;
            }
            pos += 2; // 跳过 '#' 和进制字母，从后面继续看
        }
        bool negative = false;
        if (pos < number.size() && (number[pos] == '-' || number[pos] == '+'))
        {
            negative = (number[pos] == '-');
            ++pos;
        }
        if (pos >= number.size())
            return std::nullopt;
        constexpr int64_t int_max = std::numeric_limits<int>::max();                            // 2147483647
        constexpr int64_t int_min_abs = -static_cast<int64_t>(std::numeric_limits<int>::min()); // 2147483648
        const int64_t num_limit = negative ? int_min_abs : int_max;
        const size_t slash = number.find('/', pos);
        if (slash == std::string::npos)
        {
            auto result = parse_uint(number, pos, number.size(), radix, num_limit);
            if (!result)
                return std::nullopt;
            const int64_t signed_val = negative ? -(*result) : *result;
            return static_cast<int>(signed_val);
        }
        else
        {
            if (number.find('/', slash + 1) != std::string::npos)
                return std::nullopt;
            auto fenzi = parse_uint(number, pos, slash, radix, num_limit);
            auto fenmu = parse_uint(number, slash + 1, number.size(), radix, int_max);
            if (!fenzi || !fenmu || *fenmu == 0)
                return std::nullopt;
            if (*fenzi == 0)
                return 0;
            const int64_t gc = std::gcd(*fenzi, *fenmu);
            const int64_t signed_num = negative ? -(*fenzi / gc) : (*fenzi / gc);
            const int64_t reduced_den = *fenmu / gc;
            if (reduced_den == 1)
                return static_cast<int>(signed_num);
            return std::pair<int, int>{static_cast<int>(signed_num), static_cast<int>(reduced_den)};
        }
    }
}

namespace Reader
{
    CharStream::CharStream(std::istream &input) : in_(input) {}

    int CharStream::peek() const
    {
        return in_.peek();
    }

    int CharStream::get()
    {
        const int character = in_.get();
        if (character == '\n')
            ++line_;
        return character;
    }

    namespace
    {
        void skip_trivia(CharStream &stream)
        {
            while (stream.peek() != -1)
            {
                const int ch = stream.peek();
                if (std::isspace(static_cast<unsigned char>(ch)) != 0)
                {
                    stream.get(); // 吃掉空白符
                }
                else if (ch == ';')
                {
                    while (stream.peek() != -1 && stream.get() != '\n')
                    {
                    }
                }
                else
                {
                    break; // 遇到有用字符了，停下！
                }
            }
        }

        std::string read_token(CharStream &stream)
        {
            std::string token;
            while (stream.peek() != -1)
            {
                const int ch = stream.peek();
                if (Lexer::CharSets::is_delimiter(static_cast<char>(ch)))
                    break;
                token.push_back(static_cast<char>(stream.get()));
            }
            return token;
        }
        Datum read_string(CharStream &stream)
        {
            stream.get();
            std::string result;
            while (true)
            {
                const int ch = stream.peek();
                if (ch == -1)
                {
                    throw SchemeException::Reading_Error("Unclosed string");
                }
                if (ch == '"')
                {
                    stream.get();
                    return Datum(new StringDatum(std::move(result)));
                }
                if (ch == '\\')
                {
                    stream.get();
                    const int esc = stream.get();
                    if (esc == -1)
                    {
                        throw SchemeException::Reading_Error("Unclosed string");
                    }
                    switch (esc)
                    {
                    case 'n':
                        result.push_back('\n');
                        break;
                    case 't':
                        result.push_back('\t');
                        break;
                    case '"':
                        result.push_back('"');
                        break;
                    case '\\':
                        result.push_back('\\');
                        break;
                    default:
                        throw SchemeException::Reading_Error("Unknown escape sequence");
                    }
                }

                else
                {
                    result.push_back(static_cast<char>(stream.get()));
                }
            }
        }

        Datum read_hash(CharStream &stream)
        {
            stream.get();
            const int next = stream.peek();
            if (next == -1)
            {
                throw SchemeException::Reading_Error("Unexpected end of input after #");
            }
            if (next == '\\')
            {
                stream.get();
                const int ch = stream.get();
                if (ch == -1)
                {
                    throw SchemeException::Reading_Error("Unexpected end of input after #\\");
                }
                return Datum(new CharacterDatum(static_cast<char>(ch)));
            }
            else
            {
                const std::string token = "#" + read_token(stream);
                if (token == "#t")
                    return Datum(new BooleanDatum(true));
                if (token == "#f")
                    return Datum(new BooleanDatum(false));
                else
                {
                    if (auto num = Lexer::validNumber(token))
                    {
                        if (const auto *iv = std::get_if<int>(&(*num)))
                        {
                            return Datum(new IntegerDatum(*iv));
                        }
                        const auto &rv = std::get<std::pair<int, int>>(*num);
                        return Datum(new RationalNumberDatum(rv));
                    }
                    throw SchemeException::Invalid_Token("Invalid # token: " + token);
                }
            }
        }
        Datum make_pair(Datum car, Datum cdr)
        {
            return Datum(new PairDatum({std::move(car), std::move(cdr)}));
        }
        Datum read_list(CharStream &stream)
        {
            stream.get(); // 吃掉 '('
            std::vector<Datum> elements;
            while (true)
            {
                skip_trivia(stream);
                const int ch = stream.peek();
                if (ch == -1)
                {
                    throw SchemeException::Unexpected_Token("Unclosed list");
                }
                if (ch == ')')
                {
                    stream.get();
                    Datum list = NilAccessor::nil_datum();
                    for (auto it = elements.rbegin(); it != elements.rend(); ++it)
                    {
                        list = make_pair(*it, std::move(list));
                    }
                    return list;
                }
                if (ch == '.')
                {
                    const std::string token = read_token(stream);
                    if (token == ".")
                    {
                        if (elements.empty())
                        {
                            throw SchemeException::Unexpected_Token("Dotted pair missing leading element");
                        }
                        // 读点后面唯一的一个尾巴元素 tail
                        Datum tail = read_datum(stream);
                        // 尾巴后面跳过空白后，必须紧跟着 ')'（拦住 (a . b c) 和 (a . b . c)）
                        skip_trivia(stream);
                        if (stream.peek() != ')')
                        {
                            throw SchemeException::Unexpected_Token("Expected ')' after dotted pair tail");
                        }
                        stream.get(); // 吃掉 ')'

                        Datum list = std::move(tail);
                        for (auto it = elements.rbegin(); it != elements.rend(); ++it)
                        {
                            list = make_pair(*it, std::move(list));
                        }
                        return list;
                    }
                    // 如果不是单独的 "."，比如是 "..."，则按合法符号放进 elements
                    if (Lexer::validSymbol(token))
                    {
                        elements.emplace_back(new SymbolDatum(token));
                        continue;
                    }
                    throw SchemeException::Invalid_Token("Invalid token in list: " + token);
                }
                // 否则读取下一个元素
                elements.emplace_back(read_datum(stream));
            }
        }
    }

    Datum read_datum(CharStream &stream)
    {
        skip_trivia(stream);
        const int ch = stream.peek();
        if (ch == -1)
        {
            throw SchemeException::Reading_Error("Unexpected EOF");
        }

        if (ch == '(')
            return read_list(stream);
        if (ch == ')')
        {
            stream.get();
            throw SchemeException::Unexpected_Token("Unexpected ')'");
        }
        if (ch == '\'')
        {
            stream.get();
            Datum quoted = read_datum(stream);
            return make_pair(
                Datum(new SymbolDatum("quote")),
                make_pair(std::move(quoted), NilAccessor::nil_datum()));
        }
        if (ch == '"')
            return read_string(stream);
        if (ch == '#')
            return read_hash(stream);

        const std::string token = read_token(stream);
        if (token.empty() || token == ".")
        {
            throw SchemeException::Unexpected_Token("Unexpected token: " + token);
        }
        if (auto num = Lexer::validNumber(token))
        {
            if (const auto *iv = std::get_if<int>(&(*num)))
            {
                return Datum(new IntegerDatum(*iv));
            }
            const auto &rv = std::get<std::pair<int, int>>(*num);
            return Datum(new RationalNumberDatum(rv));
        }
        if (Lexer::validSymbol(token))
        {
            return Datum(new SymbolDatum(token));
        }
        throw SchemeException::Invalid_Token("Invalid token: " + token);
    }
}