#include "Reader.h"
#include "Exception.h"

#include <stdexcept>
#include <cctype>
#include <cstdint>
#include <limits> 
#include <numeric>

namespace Lexer {
    bool validSymbol(const std::string& symbol)
    {
        if (symbol.empty()) return false;
        if (symbol.size() == 1 && CharSets::is_peculiar_identifier(symbol[0])) return true;
        if (symbol == "...") return true;
        if (!CharSets::is_initial(symbol[0])) return false;
        for (size_t i = 1; i < symbol.size(); ++i) {
            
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
        if (radix == 2) {
            return ch == '0' || ch == '1';
        } else if (radix == 8) {
            return ch >= '0' && ch <= '7';
        } else if (radix == 10) {
            return CharSets::is_digit(ch);
        } else if (radix == 16) {
            return CharSets::is_hex_digit(ch);
        }
        return false;
    }

    namespace {
        int digital_value(char ch)
        {
            if (ch >= '0' && ch <= '9') {
                return ch - '0';
            }
            if (ch >= 'a' && ch <= 'f') {
                return ch - 'a' + 10;
            }
            if (ch >= 'A' && ch <= 'F') {
                return ch - 'A' + 10;
            }
            return -1;
        }
      std::optional<int64_t> parse_uint(const std::string& text, size_t start, size_t end, size_t radix, int64_t max_val){
        if (start >= end) return std::nullopt;
        int64_t acc = 0;
        for (size_t i = start;i < end;++i){
            if (!digit_check(radix, text[i])) {
                return std::nullopt;
            }
            int d = digital_value(text[i]);
            if (acc > (max_val - d) / static_cast<int64_t>(radix)) return std::nullopt;
            acc = acc * static_cast<int64_t>(radix) + d;
        }
        return acc;
      }
    }

    std::optional<std::variant<int, std::pair<int, int>>>
    validNumber(const std::string& number) 
    {
        if (number.empty()) return std::nullopt;
        size_t pos = 0;
        size_t radix = 10;
        if (number[pos] == '#') {
        if (number.size() < 2) return std::nullopt;
        switch (number[pos + 1]) {
        case 'b': radix = 2; break;
        case 'o': radix = 8; break;
        case 'd': radix = 10; break;
        case 'x': radix = 16; break; 
        default: return std::nullopt;
    }
    pos += 2; // 跳过 '#' 和进制字母，从后面继续看
}
    bool negative = false;
    if (pos < number.size() && (number[pos] == '-' || number[pos] == '+')) {
        negative = (number[pos] == '-');
        ++pos;
    }
    if (pos >= number.size()) return std::nullopt;
    constexpr int64_t int_max = std::numeric_limits<int>::max(); // 2147483647
    constexpr int64_t int_min_abs = -static_cast<int64_t>(std::numeric_limits<int>::min()); // 2147483648
    const int64_t num_limit = negative ? int_min_abs : int_max;
    const size_t slash = number.find('/', pos);
    if(slash == std::string::npos) {
        auto result = parse_uint(number, pos, number.size(), radix, num_limit);
        if (!result) return std::nullopt;
        const int64_t signed_val = negative ? -(*result) : *result;
        return static_cast<int>(signed_val);
        
    }else {
        if (number.find('/', slash + 1) != std::string::npos) return std::nullopt;
        auto fenzi = parse_uint(number, pos, slash, radix, num_limit);
        auto fenmu = parse_uint(number, slash + 1, number.size(), radix, int_max);
        if (!fenzi || !fenmu || *fenmu == 0) return std::nullopt;
        if(*fenzi == 0) return 0;
        const int64_t gc = std::gcd(*fenzi, *fenmu);
        const int64_t signed_num = negative ? -(*fenzi / gc) : (*fenzi / gc);
        const int64_t reduced_den = *fenmu / gc;
        if (reduced_den == 1) return static_cast<int>(signed_num);
        return std::pair<int, int>{static_cast<int>(signed_num), static_cast<int>(reduced_den)};
    }
    }
}


namespace Reader {
    CharStream::CharStream(std::istream& input) : in_(input) {}

    int CharStream::peek() const
    {
        return in_.peek();
    }

    int CharStream::get()
    {
        const int character = in_.get();
        if (character == '\n') ++line_;
        return character;
    }

    Datum read_datum(CharStream&)
    {
        // TODO Reader: How should atoms, lists, comments, and abbreviations be read?
        throw SchemeException::Reader_Error("Reader implementation is incomplete");
    }
}
