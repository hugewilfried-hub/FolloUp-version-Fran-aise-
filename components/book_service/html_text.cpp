#include "html_text.h"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace book_service {
namespace {

struct NamedEntity {
    const char* name;
    uint32_t codepoint;
};

// The entities XHTML books actually use; anything else is kept as written.
constexpr NamedEntity kEntities[] = {
    {"amp", '&'},       {"lt", '<'},          {"gt", '>'},         {"quot", '"'},
    {"apos", '\''},     {"nbsp", 0xA0},       {"hellip", 0x2026},  {"rsquo", 0x2019},
    {"lsquo", 0x2018},  {"rdquo", 0x201D},    {"ldquo", 0x201C},   {"laquo", 0xAB},
    {"raquo", 0xBB},    {"mdash", 0x2014},    {"ndash", 0x2013},   {"oelig", 0x153},
    {"OElig", 0x152},   {"eacute", 0xE9},     {"egrave", 0xE8},    {"ecirc", 0xEA},
    {"agrave", 0xE0},   {"acirc", 0xE2},      {"ccedil", 0xE7},    {"ucirc", 0xFB},
    {"ugrave", 0xF9},   {"icirc", 0xEE},      {"ocirc", 0xF4},     {"euml", 0xEB},
    {"iuml", 0xEF},     {"Eacute", 0xC9},     {"Agrave", 0xC0},    {"Ccedil", 0xC7},
    {"thinsp", 0x2009}, {"shy", 0},           {"copy", 0xA9},      {"deg", 0xB0},
};

bool IsSpace(char c)
{
    return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f';
}

bool NameIs(std::string_view name, const char* expected)
{
    return name == expected;
}

bool IsHeading(std::string_view name)
{
    return name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6';
}

bool IsBlock(std::string_view name)
{
    static constexpr const char* kBlocks[] = {
        "p",   "div", "br",  "li",      "tr",      "blockquote", "section", "article",
        "hr",  "dd",  "dt",  "table",   "ul",      "ol",         "pre",     "figure",
        "aside", "header", "footer", "nav", "td", "th", "caption", "body",
    };
    for (const char* block : kBlocks) {
        if (name == block) {
            return true;
        }
    }
    return false;
}

bool IsSkipped(std::string_view name)
{
    return NameIs(name, "head") || NameIs(name, "style") || NameIs(name, "script") ||
           NameIs(name, "title") || NameIs(name, "svg");
}

// Finds "</name" (case-insensitive) from `from`; returns the offset of the closing '>' + 1.
size_t SkipElement(const char* html, size_t length, size_t from, std::string_view name)
{
    for (size_t i = from; i + name.size() + 2 <= length; ++i) {
        if (html[i] != '<' || html[i + 1] != '/') {
            continue;
        }
        bool match = true;
        for (size_t k = 0; k < name.size(); ++k) {
            if (std::tolower(static_cast<unsigned char>(html[i + 2 + k])) != name[k]) {
                match = false;
                break;
            }
        }
        if (!match) {
            continue;
        }
        const char* close = static_cast<const char*>(std::memchr(html + i, '>', length - i));
        return close == nullptr ? length : static_cast<size_t>(close - html) + 1;
    }
    return length;
}

// Decodes the entity starting at html[pos] == '&'. Returns the bytes consumed (0 if it is
// not a recognised entity).
size_t DecodeEntity(const char* html, size_t length, size_t pos, BookTextBuilder* builder)
{
    const size_t max_end = pos + 12 < length ? pos + 12 : length;
    size_t end = pos + 1;
    while (end < max_end && html[end] != ';' && html[end] != '&' && !IsSpace(html[end])) {
        ++end;
    }
    if (end >= max_end || html[end] != ';') {
        return 0;
    }
    const std::string_view body(html + pos + 1, end - pos - 1);
    if (body.empty()) {
        return 0;
    }
    uint32_t codepoint = 0;
    bool known = false;
    if (body[0] == '#') {
        const bool hex = body.size() > 1 && (body[1] == 'x' || body[1] == 'X');
        const std::string digits(body.substr(hex ? 2 : 1));
        char* parse_end = nullptr;
        const unsigned long value = std::strtoul(digits.c_str(), &parse_end, hex ? 16 : 10);
        known = !digits.empty() && parse_end != nullptr && *parse_end == '\0' && value < 0x110000;
        codepoint = static_cast<uint32_t>(value);
    } else {
        for (const NamedEntity& entity : kEntities) {
            if (body == entity.name) {
                codepoint = entity.codepoint;
                known = true;
                break;
            }
        }
    }
    if (!known) {
        return 0;
    }
    if (codepoint == 0 || codepoint == 0xAD) {
        // soft hyphen: invisible
    } else if (codepoint == ' ' || codepoint == '\n' || codepoint == '\t') {
        builder->AddSpace();
    } else {
        builder->AddCodepoint(codepoint);
    }
    return end - pos + 1;
}

}  // namespace

void AppendHtmlText(const char* html, size_t length, BookTextBuilder* builder)
{
    size_t pos = 0;
    while (pos < length) {
        const char c = html[pos];
        if (c == '<') {
            if (pos + 4 <= length && std::memcmp(html + pos, "<!--", 4) == 0) {
                const char* end = std::strstr(html + pos + 4, "-->");
                pos = end == nullptr ? length : static_cast<size_t>(end - html) + 3;
                continue;
            }
            const char* tag_end = static_cast<const char*>(std::memchr(html + pos, '>', length - pos));
            if (tag_end == nullptr) {
                break;
            }
            const size_t after_tag = static_cast<size_t>(tag_end - html) + 1;
            size_t name_start = pos + 1;
            const bool closing = name_start < length && html[name_start] == '/';
            if (closing) {
                ++name_start;
            }
            char name_buffer[16] = {};
            size_t name_length = 0;
            for (size_t i = name_start; i < after_tag - 1 && name_length < sizeof(name_buffer) - 1;
                 ++i) {
                const unsigned char ch = static_cast<unsigned char>(html[i]);
                if (ch == ':') {
                    name_length = 0;  // drop a namespace prefix such as "xhtml:"
                    continue;
                }
                if (!std::isalnum(ch)) {
                    break;
                }
                name_buffer[name_length++] = static_cast<char>(std::tolower(ch));
            }
            const std::string_view name(name_buffer, name_length);
            const bool self_closing = after_tag >= 2 && html[after_tag - 2] == '/';

            if (!closing && !self_closing && IsSkipped(name)) {
                pos = SkipElement(html, length, after_tag, name);
                continue;
            }
            if (IsHeading(name)) {
                builder->BreakSection();
            } else if (IsBlock(name)) {
                builder->BreakParagraph();
            }
            pos = after_tag;
            continue;
        }
        if (c == '&') {
            const size_t consumed = DecodeEntity(html, length, pos, builder);
            if (consumed > 0) {
                pos += consumed;
                continue;
            }
        }
        if (IsSpace(c)) {
            builder->AddSpace();
            ++pos;
            continue;
        }
        // Copy a run of ordinary bytes (UTF-8 passes through untouched).
        size_t run = pos + 1;
        while (run < length && html[run] != '<' && html[run] != '&' && !IsSpace(html[run])) {
            ++run;
        }
        builder->AddBytes(html + pos, run - pos);
        pos = run;
    }
    builder->BreakSection();
}

}  // namespace book_service
