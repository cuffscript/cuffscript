#pragma once

#include "../common/Token.h"
#include "../common/CuffError.h"
#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace cuff
{

    // ---- reserved words -------------------------------------------------------------------------------------------

    inline const std::unordered_map<std::string, TokenType> &keywordMap()
    {
#define CUFF_WORD_ENTRY(name, text) {text, TokenType::name},
        static const std::unordered_map<std::string, TokenType> m = {CUFF_RESERVED_WORDS(CUFF_WORD_ENTRY)};
#undef CUFF_WORD_ENTRY
        return m;
    }

    class KeywordClassifier
    {
    public:
        static TokenType classify(const std::string &word)
        {
            // Most words are names, and most names show at a glance that they are no reserved word.
#define CUFF_WORD_LENGTH(name, text) sizeof(text) - 1,
            constexpr size_t kLongest = std::max({CUFF_RESERVED_WORDS(CUFF_WORD_LENGTH) size_t(0)});
#undef CUFF_WORD_LENGTH
            if (word.size() < 2 || word.size() > kLongest || word[0] < 'a' || word[0] > 'z')
                return TokenType::IDENTIFIER;
            const auto &m = keywordMap();
            auto it = m.find(word);
            if (it != m.end())
                return it->second;
            return TokenType::IDENTIFIER;
        }
    };

    // ---- the colon rule -------------------------------------------------------------------------------------------

    class ColonValidator
    {
    public:
        static void validate(const std::vector<Token> &tokens)
        {
            for (size_t i = 0; i < tokens.size(); ++i)
            {
                if (!tokens[i].is(TokenType::COLON))
                    continue;

                const Token &colon = tokens[i];

                if (colon.hasSpaceBefore)
                {
                    throw SyntaxError("space before ':' is not allowed", colon.location);
                }
            }
        }
    };

    // ---- the lexer ------------------------------------------------------------------------------------------------

    class Lexer
    {
    public:
        explicit Lexer(std::vector<Token> rawTokens) : tokens_(std::move(rawTokens)) {}

        std::vector<Token> lex()
        {
            ColonValidator::validate(tokens_);

            for (auto &tok : tokens_)
            {
                if (tok.type == TokenType::WORD)
                {
                    if (tok.value.empty())
                        continue;
                    tok.type = KeywordClassifier::classify(tok.value);
                }
            }

            return std::move(tokens_);
        }

    private:
        std::vector<Token> tokens_;
    };

}
