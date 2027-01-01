#pragma once

#include "CuffError.h"
#include "SourceText.h"
#include "Text.h"
#include <algorithm>
#include <exception>
#include <new>
#include <memory>
#include <string>

namespace cuff
{

    // The source line an error points at, ready to be drawn: the line, its number, the padding that carries the
    // marks to the right column, and the marks themselves, one "^" per display column of the offending token.
    struct Snippet
    {
        int line = 1;
        std::string text;
        std::string pad;
        std::string marks;
    };

    // Where the token that starts at byte `i` of `t` ends: a word or number, a string (with its f or p prefix), a
    // two-character operator, or one character.
    inline size_t tokenEnd(const std::string &t, size_t i)
    {
        if (i >= t.size())
            return i;
        const auto isWord = [](unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
        const auto stringEnd = [&t](size_t quote) {
            size_t j = quote + 1;
            while (j < t.size())
            {
                if (t[j] == '\\')
                    j += 2;
                else if (t[j] == t[quote])
                    return j + 1;
                else
                    ++j;
            }
            return t.size();
        };

        const unsigned char c = static_cast<unsigned char>(t[i]);
        if (c == '"' || c == '\'')
            return stringEnd(i);
        if (isWord(c))
        {
            size_t j = i + 1;
            while (j < t.size() && isWord(static_cast<unsigned char>(t[j])))
                ++j;
            if (c >= '0' && c <= '9' && j + 1 < t.size() && t[j] == '.' && t[j + 1] >= '0' && t[j + 1] <= '9')
            {
                ++j;
                while (j < t.size() && t[j] >= '0' && t[j] <= '9')
                    ++j;
            }
            if (j == i + 1 && (c == 'f' || c == 'p') && j < t.size() && (t[j] == '"' || t[j] == '\''))
                return stringEnd(j);
            return j;
        }
        if (c >= 0x80)
        {
            size_t j = i;
            utf8::decode(t, j);
            return j;
        }
        if (i + 1 < t.size())
        {
            const char a = t[i], b = t[i + 1];
            if ((a == '*' && b == '*') || (b == '=' && std::string("<>!=+-*/").find(a) != std::string::npos) || (a == '-' && b == '>'))
                return i + 2;
        }
        return i + 1;
    }

    constexpr size_t kSnippetBytes = 300; // the most of a line that a report shows

    // Finds the source line `loc` points at. The padding is placed by display width, not by byte or code point
    // count: a tab in the line is copied into the padding (so it lines up whatever the terminal's tab stops are),
    // and a wide character such as Hangul takes two columns. Returns false when there is no source to draw from.
    inline bool buildSnippet(const std::string &source, const SourceLocation &loc, Snippet &out)
    {
        if (source.empty() || loc.offset < 0 || loc.line == 0)
            return false;

        const size_t bom = (source.size() >= 3 && static_cast<unsigned char>(source[0]) == 0xEF &&
                            static_cast<unsigned char>(source[1]) == 0xBB && static_cast<unsigned char>(source[2]) == 0xBF)
                               ? 3
                               : 0;
        size_t offset = std::min(static_cast<size_t>(loc.offset), source.size());

        size_t lineStart = 0;
        if (offset > 0)
        {
            const size_t prevNewline = source.rfind('\n', offset - 1);
            if (prevNewline != std::string::npos)
                lineStart = prevNewline + 1;
        }
        size_t lineEnd = source.find('\n', offset);
        if (lineEnd == std::string::npos)
            lineEnd = source.size();

        // A location just past the final newline would draw an empty line; use the last line of text instead.
        if (lineStart == lineEnd && lineStart == source.size() && lineStart > 0)
        {
            lineEnd = lineStart - 1;
            lineStart = lineEnd > 0 ? source.rfind('\n', lineEnd - 1) : std::string::npos;
            lineStart = lineStart == std::string::npos ? 0 : lineStart + 1;
            offset = lineEnd;
        }
        if (lineStart < bom)
            lineStart = bom;
        if (offset < lineStart)
            offset = lineStart;
        if (lineStart > lineEnd)
            return false;

        out.line = 1 + static_cast<int>(std::count(source.begin() + static_cast<std::ptrdiff_t>(bom),
                                                   source.begin() + static_cast<std::ptrdiff_t>(lineStart), '\n'));
        if (lineEnd > lineStart && source[lineEnd - 1] == '\r')
            --lineEnd;
        offset = std::min(offset, lineEnd);

        // Of a line too long to look at, the part around the place is shown: ..., 1, nope, 2, ...
        size_t from = lineStart, to = lineEnd;
        if (to - from > kSnippetBytes)
        {
            const auto atCharacter = [&](size_t i)
            {
                for (int k = 0; k < 3 && i > lineStart && i < lineEnd && (static_cast<unsigned char>(source[i]) & 0xC0) == 0x80; ++k)
                    --i;
                return i;
            };
            from = atCharacter(std::min(offset - std::min(offset - from, kSnippetBytes / 2), to - kSnippetBytes));
            to = atCharacter(std::min(from + kSnippetBytes + 3, to)); // 3: `from` may have moved, and the place can be the end
        }
        const std::string before = from > lineStart ? "..." : "";
        out.text = before + source.substr(from, to - from) + (to < lineEnd ? "..." : "");

        const size_t prefixBytes = before.size() + (offset - from);
        out.pad.clear();
        size_t lastColumns = 0; // the columns of the last character before the offending one (0 after a tab)
        for (size_t i = 0; i < prefixBytes;)
        {
            const char32_t cp = utf8::decode(out.text, i);
            if (cp == U'\t')
            {
                out.pad += '\t';
                lastColumns = 0;
                continue;
            }
            const int w = width::cpWidth(cp);
            if (w > 0)
                lastColumns = static_cast<size_t>(w);
            out.pad.append(static_cast<size_t>(std::max(w, 0)), ' ');
        }

        // A character that takes no column of its own, such as a combining accent, is drawn on top of the one before
        // it, so the marks start under that one.
        size_t columns = 0;
        if (prefixBytes < out.text.size() && lastColumns > 0 && out.pad.size() >= lastColumns)
        {
            size_t i = prefixBytes;
            const char32_t first = utf8::decode(out.text, i);
            if (first >= 0x300 && width::cpWidth(first) == 0)
            {
                out.pad.resize(out.pad.size() - lastColumns);
                columns = lastColumns;
            }
        }
        for (size_t i = prefixBytes, end = tokenEnd(out.text, prefixBytes); i < end;)
        {
            const char32_t cp = utf8::decode(out.text, i);
            columns += static_cast<size_t>(std::max(width::cpWidth(cp), 0));
        }
        out.marks.assign(std::max<size_t>(columns, 1), '^');
        return true;
    }

    // The three lines that show where it went wrong, then the message beside the marks:
    //
    //       |
    //     3 |     set returnable func add(number a, number b) do:
    //       |     ^^^ unexpected keyword
    //
    // `indent` goes in front of every line. A message of several lines keeps its lines under the first one.
    inline std::string formatSnippet(const Snippet &s, const std::string &label, const std::string &indent = std::string())
    {
        const std::string number = std::to_string(s.line);
        const std::string gutter = indent + std::string(number.size(), ' ') + " |";
        std::string out = gutter + "\n" + indent + number + " |";
        if (!s.text.empty())
            out += " " + s.text;
        out += "\n" + gutter + " " + s.pad + s.marks;
        if (label.empty())
            return out;
        const std::string under = gutter + " " + s.pad + std::string(s.marks.size(), ' ');
        size_t from = 0;
        bool first = true;
        while (true)
        {
            const size_t nl = label.find('\n', from);
            const std::string piece = label.substr(from, nl == std::string::npos ? std::string::npos : nl - from);
            out += first ? " " + piece : "\n" + under + " " + piece;
            first = false;
            if (nl == std::string::npos)
                break;
            from = nl + 1;
        }
        return out;
    }

    // "[E4-006] Runtime Error at line 3, column 9". An error that came from another file says which:
    // "[E4-006] Runtime Error in 'lib/helper.cuff' at line 3, column 9".
    inline std::string errorHeadlineOnly(const CuffError &e)
    {
        std::string out = "[" + errorCodeTag(e.code) + "] " + e.category;
        if (e.location.line == 0)
            return out; // raised for a host program's own request: there is no text to point into
        if (e.source && !e.source->name.empty())
            out += " in '" + e.source->name + "'";
        return out + " at " + e.location.toString();
    }

    // The same with the message after it, for an error that has no source line to draw:
    // "[E4-006] Runtime Error at line 3, column 9: division by zero".
    inline std::string errorHeadline(const CuffError &e)
    {
        return errorHeadlineOnly(e) + ": " + e.message;
    }

    // "  hint: ..." after a blank line; a hint of several lines keeps its lines under the first one.
    inline std::string formatHint(const std::string &hint)
    {
        std::string out = "\n\n  hint: ";
        for (const char c : hint)
        {
            out += c;
            if (c == '\n')
                out += "        ";
        }
        return out;
    }

    // Line `line` of `text`, without the spaces it starts and ends with, and cut at 60 characters.
    inline std::string traceLineText(const SourceRef &source, int line)
    {
        if (!source || line < 1)
            return std::string();
        const std::string &t = source->text;
        size_t start = 0;
        for (int k = 1; k < line; ++k)
        {
            start = t.find('\n', start);
            if (start == std::string::npos)
                return std::string();
            ++start;
        }
        size_t end = t.find('\n', start);
        if (end == std::string::npos)
            end = t.size();
        while (start < end && (t[start] == ' ' || t[start] == '\t'))
            ++start;
        while (end > start && (t[end - 1] == ' ' || t[end - 1] == '\t' || t[end - 1] == '\r'))
            --end;
        std::string out = t.substr(start, end - start);
        if (utf8::length(out) > 60)
        {
            size_t off = 0;
            for (int k = 0; k < 57 && off < out.size(); ++k)
                off += utf8::seqLen(static_cast<unsigned char>(out[off]));
            out = out.substr(0, std::min(off, out.size())) + "...";
        }
        return out;
    }

    // The calls an error came out of, outermost last, under its report:
    //
    //   in divide, called from:
    //     line 5 in average: return divide(total, count)
    //     line 9: print(average([]))
    //
    // Nothing for an error at the top level, which no call led to.
    inline std::string formatTrace(const CuffError &e)
    {
        const std::vector<const TraceEntry *> all = e.traceEntries();
        if (all.empty() || (all.size() == 1 && all[0]->repeated == 0))
            return std::string();
        auto where = [](const TraceEntry &t)
        {
            const bool named = t.source && !t.source->name.empty();
            if (t.function.empty())
                return named ? "the top level of '" + t.source->name + "'" : std::string("the top level");
            return named ? t.function + " ('" + t.source->name + "')" : t.function;
        };
        auto row = [](const TraceEntry &t)
        {
            std::string out = "\n    line " + std::to_string(t.location.line);
            if (!t.function.empty())
                out += " in " + t.function;
            if (t.source && !t.source->name.empty())
                out += (t.function.empty() ? " of '" : " ('") + t.source->name + (t.function.empty() ? "'" : "')");
            const std::string code = traceLineText(t.source, t.location.line);
            if (!code.empty())
                out += ": " + code;
            return out;
        };
        std::string out = "\n\n  in " + where(*all[0]) + ", called from:";
        if (all[0]->repeated > 0)
            out += row(*all[0]) + " (" + std::to_string(all[0]->repeated) + (all[0]->repeated == 1 ? " time)" : " times)");
        for (size_t i = 1; i < all.size(); ++i)
        {
            if (i == CuffError::kTraceHead && e.traceOmitted > 0)
                out += "\n    ... " + std::to_string(e.traceOmitted) + (e.traceOmitted == 1 ? " more call" : " more calls");
            out += row(*all[i]);
            if (all[i]->repeated > 0)
                out += " (and " + std::to_string(all[i]->repeated) + (all[i]->repeated == 1 ? " more time)" : " more times)");
        }
        return out;
    }

    // The full report: the headline, the source line with the message beside its marks, anything related, the calls
    // that led to it, then the hint. The line is taken from the text the error itself points into (e.source) and only falls back to
    // `fallbackSource`, the program the caller ran, for an error that carries none.
    inline std::string renderErrorWithSnippet(const CuffError &e, const std::string &fallbackSource)
    {
        Snippet snippet;
        std::string out;
        if (buildSnippet(e.source ? e.source->text : fallbackSource, e.location, snippet))
            out = errorHeadlineOnly(e) + "\n" + formatSnippet(snippet, e.message);
        else
            out = errorHeadline(e);
        if (!e.related.empty())
            out += "\n\n" + e.related;
        out += formatTrace(e);
        if (!e.hint.empty())
            out += formatHint(e.hint);
        return out + e.more;
    }

    // What a front end prints for the exception currently being handled, in the engine's one report format.
    // Call it from inside a catch block. `source` is the text the failed run was given: an error that does
    // not already name its own text is drawn against that.
    inline std::string renderCurrentException(const SourceRef &source)
    {
        try
        {
            throw;
        }
        catch (CuffError &e)
        {
            e.attachSource(source);
            return renderErrorWithSnippet(e, std::string());
        }
        catch (const std::bad_alloc &)
        {
            return "[" + errorCodeTag(ErrorCode::OutOfMemory) + "] " + errorCategoryName(ErrorCode::OutOfMemory) +
                   ": the program ran out of memory";
        }
        catch (const std::exception &e)
        {
            return std::string("Internal error: ") + e.what();
        }
        catch (...)
        {
            return "Internal error: unknown exception";
        }
    }

    // The same, for a caller that must not fail in turn. When memory has run out, writing the report can run out
    // again, and that second failure would leave a `catch` block and end the process. `reserve` is memory the
    // caller set aside for this moment: it is released before a second try. A report that still cannot be written
    // is the code alone, which a std::string holds without asking for memory.
    inline std::string renderCurrentExceptionSafely(const SourceRef &source, std::unique_ptr<char[]> *reserve = nullptr) noexcept
    {
        try
        {
            return renderCurrentException(source);
        }
        catch (...)
        {
        }
        if (reserve)
            reserve->reset();
        try
        {
            return renderCurrentException(source);
        }
        catch (...)
        {
        }
        try
        {
            return "[" + errorCodeTag(ErrorCode::OutOfMemory) + "] " + errorCategoryName(ErrorCode::OutOfMemory) +
                   ": the program ran out of memory";
        }
        catch (...)
        {
            return "[E6-003]";
        }
    }

}
