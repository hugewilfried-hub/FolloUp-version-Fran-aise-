#include "epaper_ui/reader_page.h"

#include <algorithm>

#include "epaper_ui/bitmap_font.h"
#include "epaper_ui/checkbox.h"
#include "render_utils.h"

namespace epaper_ui {
namespace {

constexpr int kSideInset = design::spacing::k24;
constexpr int kTopGap = design::spacing::k14;
constexpr int kLineGap = 4;
constexpr int kBottomInset = design::spacing::k12;
constexpr int kInfoGap = design::spacing::k8;
constexpr auto kInfoRole = design::TypographyRole::kDetail;

constexpr int kLibrarySideInset = design::spacing::k16;
constexpr int kLibraryTitleGap = design::spacing::k12;
constexpr int kLibraryRowHeight = 64;
constexpr int kFooterTopGap = design::spacing::k8;
constexpr auto kLibraryTitleRole = design::TypographyRole::kHeadingH1;
constexpr auto kLibraryRowRole = design::TypographyRole::kLabelMediumBold;
constexpr auto kMessageRole = design::TypographyRole::kBodyLarge;

int FooterTop(int portrait_height)
{
    return portrait_height - design::global_footer::kBottomPadding -
           design::global_footer::kButtonSize;
}

int InfoLineTop(int portrait_height)
{
    return portrait_height - kBottomInset - LineHeight(kInfoRole);
}

// Width of text[start, start+length) (UTF-8 aware).
int Measure(design::TypographyRole role, std::string_view text, size_t start, size_t length)
{
    return MeasureText(role, text.substr(start, length));
}

size_t NextCharEnd(std::string_view text, size_t index)
{
    size_t next = index;
    (void)epaper_font::NextGlyphCode(text, &next);
    return next;
}

int LibraryListTop()
{
    return StatusBarHeight() + design::spacing::k16 + LineHeight(kLibraryTitleRole) +
           kLibraryTitleGap;
}

}  // namespace

ReaderTextMetrics ReaderTextMetricsFor(int portrait_width, int portrait_height, ReaderTextSize size)
{
    ReaderTextMetrics metrics = {};
    switch (size) {
        case ReaderTextSize::kSmall:
            metrics.role = design::TypographyRole::kBodySmall;
            break;
        case ReaderTextSize::kLarge:
            metrics.role = design::TypographyRole::kBodyLarge;
            break;
        case ReaderTextSize::kXLarge:
            metrics.role = design::TypographyRole::kBodyXLarge;
            break;
        case ReaderTextSize::kNormal:
        default:
            metrics.role = design::TypographyRole::kBody;
            break;
    }
    metrics.left = kSideInset;
    metrics.top = StatusBarHeight() + kTopGap;
    metrics.width = std::max(0, portrait_width - (2 * kSideInset));
    metrics.line_height = LineHeight(metrics.role) + kLineGap;
    const int text_bottom = InfoLineTop(portrait_height) - kInfoGap;
    metrics.max_lines = std::max(1, (text_bottom - metrics.top) / metrics.line_height);
    metrics.indent = MeasureText(metrics.role, "    ");
    return metrics;
}

uint32_t LayoutReaderPage(std::string_view text,
                          uint32_t start,
                          const ReaderTextMetrics& metrics,
                          std::vector<ReaderTextLine>* lines)
{
    if (lines != nullptr) {
        lines->clear();
    }
    size_t pos = std::min<size_t>(start, text.size());
    // A page never starts with blank lines.
    while (pos < text.size() && text[pos] == '\n') {
        ++pos;
    }
    const int space_width = MeasureText(metrics.role, " ");
    int line_count = 0;
    while (line_count < metrics.max_lines && pos < text.size()) {
        if (text[pos] == '\n') {
            // Blank line of a section break (not at the top of a page).
            ++pos;
            while (pos < text.size() && text[pos] == '\n') {
                ++pos;
            }
            if (line_count > 0) {
                if (lines != nullptr) {
                    lines->push_back({static_cast<uint32_t>(pos), 0, false});
                }
                ++line_count;
            }
            continue;
        }

        const bool paragraph_start = pos == 0 || text[pos - 1] == '\n';
        const bool after_section = pos >= 2 && text[pos - 1] == '\n' && text[pos - 2] == '\n';
        const bool indent = paragraph_start && pos > 0 && !after_section;
        const int available = metrics.width - (indent ? metrics.indent : 0);

        const size_t line_start = pos;
        size_t line_end = pos;  // end of the last word that fits
        int line_width = 0;
        bool line_has_word = false;
        size_t cursor = pos;
        while (cursor < text.size() && text[cursor] != '\n') {
            size_t word_end = cursor;
            while (word_end < text.size() && text[word_end] != ' ' && text[word_end] != '\n') {
                ++word_end;
            }
            const int word_width = Measure(metrics.role, text, cursor, word_end - cursor);
            const int needed = word_width + (line_has_word ? space_width : 0);
            if (line_width + needed <= available) {
                line_width += needed;
                line_end = word_end;
                line_has_word = true;
                cursor = word_end;
                if (cursor < text.size() && text[cursor] == ' ') {
                    ++cursor;
                }
                continue;
            }
            if (!line_has_word) {
                // A single word wider than the line: cut it between characters.
                size_t cut = cursor;
                int cut_width = 0;
                while (cut < word_end) {
                    const size_t next = NextCharEnd(text, cut);
                    const int char_width = Measure(metrics.role, text, cut, next - cut);
                    if (cut_width + char_width > available && cut > cursor) {
                        break;
                    }
                    cut_width += char_width;
                    cut = next;
                }
                line_end = cut;
                cursor = cut;
            }
            break;
        }

        if (lines != nullptr) {
            lines->push_back({static_cast<uint32_t>(line_start),
                              static_cast<uint32_t>(line_end - line_start), indent});
        }
        ++line_count;

        pos = line_end;
        // Skip the separator after the line: spaces, then the paragraph's newline.
        while (pos < text.size() && text[pos] == ' ') {
            ++pos;
        }
        if (pos < text.size() && text[pos] == '\n') {
            ++pos;
        }
    }
    return static_cast<uint32_t>(pos);
}

namespace {

// Cuts `text` (UTF-8) so that it plus "…" fits in max_width.
std::string CutWithEllipsis(design::TypographyRole role, const std::string& text, int max_width)
{
    const std::string ellipsis = "…";
    const int ellipsis_width = MeasureText(role, ellipsis);
    std::string result;
    size_t index = 0;
    while (index < text.size()) {
        size_t next = index + 1;
        while (next < text.size() && (static_cast<unsigned char>(text[next]) & 0xC0) == 0x80) {
            ++next;
        }
        const std::string candidate = result + text.substr(index, next - index);
        if (MeasureText(role, candidate) + ellipsis_width > max_width) {
            break;
        }
        result = candidate;
        index = next;
    }
    while (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }
    return result + ellipsis;
}

// Wraps to at most `max_lines` lines that all fit the width (a word too long for one line,
// or text left over, ends with "…").
std::vector<std::string> WrapLimited(design::TypographyRole role, const std::string& text,
                                     int width, size_t max_lines)
{
    std::vector<std::string> lines = WrapTextToWidth(role, text, width);
    const bool cut = lines.size() > max_lines;
    if (cut) {
        lines.resize(max_lines);
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        const bool last_cut = cut && i + 1 == lines.size();
        if (last_cut || MeasureText(role, lines[i]) > width) {
            lines[i] = CutWithEllipsis(role, lines[i], width);
        }
    }
    return lines;
}

// Story box view: the picture at the top (it is 4:3, so it fills the width), the story's
// title and state under it, and a reminder of the controls at the bottom.
void DrawStoryView(uint8_t* framebuffer,
                   int raw_width,
                   int raw_height,
                   int portrait_width,
                   int portrait_height,
                   const ReaderPageState& state)
{
    const int top = StatusBarHeight() + design::spacing::k8;
    const int box_height = (portrait_width * 3) / 4;
    int y = top;
    if (state.picture && state.picture->width > 0) {
        const ReaderPicture& picture = *state.picture;
        const int x0 = (portrait_width - picture.width) / 2;
        const int y0 = top + (box_height - picture.height) / 2;
        const int stride = (picture.width + 7) / 8;
        for (int py = 0; py < picture.height; ++py) {
            const uint8_t* row = picture.bits.data() + static_cast<size_t>(py) * stride;
            for (int px = 0; px < picture.width; ++px) {
                if ((row[px / 8] >> (7 - (px % 8))) & 1) {
                    DrawPortraitPixel(framebuffer, raw_width, raw_height, portrait_width,
                                      portrait_height, x0 + px, y0 + py, true);
                }
            }
        }
        y = top + box_height;
    } else {
        // No picture for this step: a quiet frame so the screen does not look empty.
        DrawRoundedPortraitBorder(framebuffer, raw_width, raw_height, portrait_width,
                                  portrait_height,
                                  {kLibrarySideInset, top, portrait_width - 2 * kLibrarySideInset,
                                   box_height},
                                  design::spacing::k16, 2, design::color::kBlack);
        const char* listen = "Écoute…";
        DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                           (portrait_width - MeasureText(kLibraryTitleRole, listen)) / 2,
                           top + (box_height - LineHeight(kLibraryTitleRole)) / 2, listen,
                           kLibraryTitleRole, design::color::kBlack);
        y = top + box_height;
    }

    const int width = portrait_width - 2 * kLibrarySideInset;
    y += design::spacing::k16;
    for (const std::string& line : WrapLimited(kLibraryTitleRole, state.book_label, width, 2)) {
        DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                           (portrait_width - MeasureText(kLibraryTitleRole, line)) / 2, y, line,
                           kLibraryTitleRole, design::color::kBlack);
        y += LineHeight(kLibraryTitleRole);
    }
    if (!state.page_label.empty()) {
        y += design::spacing::k8;
        DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                           (portrait_width - MeasureText(kMessageRole, state.page_label)) / 2, y,
                           state.page_label, kMessageRole, design::color::kBlack);
    }

    // Controls reminder, one short line each, at the bottom.
    std::vector<std::string> hints;
    size_t start = 0;
    while (start < state.story_hint.size()) {
        size_t end = state.story_hint.find('\n', start);
        if (end == std::string::npos) {
            end = state.story_hint.size();
        }
        hints.push_back(state.story_hint.substr(start, end - start));
        start = end + 1;
    }
    const int hint_height = LineHeight(kInfoRole) + kLineGap;
    int hint_y = portrait_height - design::spacing::k16 - static_cast<int>(hints.size()) * hint_height;
    FillPortraitRect(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                     {kLibrarySideInset, hint_y - design::spacing::k8, width, 1},
                     design::color::kBlack);
    for (const std::string& hint : hints) {
        DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                           kLibrarySideInset, hint_y, hint, kInfoRole, design::color::kBlack);
        hint_y += hint_height;
    }
}

// Code entry: title, the digit boxes, then the message (help or error) under them.
void DrawPinView(uint8_t* framebuffer,
                 int raw_width,
                 int raw_height,
                 int portrait_width,
                 int portrait_height,
                 const ReaderPageState& state)
{
    const int title_y = StatusBarHeight() + design::spacing::k16;
    DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                       kLibrarySideInset, title_y, state.title_text, kLibraryTitleRole,
                       design::color::kBlack);

    constexpr int kBoxWidth = 76;
    constexpr int kBoxHeight = 96;
    constexpr int kBoxGap = 20;
    constexpr auto kDigitRole = design::TypographyRole::kDisplay;
    const int count = static_cast<int>(state.pin_slots.size());
    const int total = count * kBoxWidth + std::max(0, count - 1) * kBoxGap;
    int x = (portrait_width - total) / 2;
    const int box_y = title_y + LineHeight(kLibraryTitleRole) + 72;
    for (int i = 0; i < count; ++i) {
        const int slot = state.pin_slots[static_cast<size_t>(i)];
        const bool focused = i == state.pin_focus;
        const UiRect box = {x, box_y, kBoxWidth, kBoxHeight};
        DrawRoundedPortraitBorder(framebuffer, raw_width, raw_height, portrait_width,
                                  portrait_height, box, 12, focused ? 5 : 2,
                                  design::color::kBlack);
        if (slot == -2) {
            // Typed digit, hidden: a filled dot.
            constexpr int kDot = 22;
            FillRoundedPortraitRect(framebuffer, raw_width, raw_height, portrait_width,
                                    portrait_height,
                                    {x + (kBoxWidth - kDot) / 2, box_y + (kBoxHeight - kDot) / 2,
                                     kDot, kDot},
                                    kDot / 2, design::color::kBlack);
        } else if (slot >= 0 && slot <= 9) {
            const std::string digit(1, static_cast<char>('0' + slot));
            DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                               x + (kBoxWidth - MeasureText(kDigitRole, digit)) / 2,
                               box_y + (kBoxHeight - LineHeight(kDigitRole)) / 2, digit,
                               kDigitRole, design::color::kBlack);
        }
        x += kBoxWidth + kBoxGap;
    }

    const int width = portrait_width - 2 * kLibrarySideInset;
    int y = box_y + kBoxHeight + 48;
    const int line_height = LineHeight(kMessageRole) + kLineGap;
    size_t start = 0;
    while (start <= state.message_text.size() && !state.message_text.empty()) {
        size_t end = state.message_text.find('\n', start);
        if (end == std::string::npos) {
            end = state.message_text.size();
        }
        for (const std::string& line :
             WrapTextToWidth(kMessageRole, state.message_text.substr(start, end - start), width)) {
            DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                               (portrait_width - MeasureText(kMessageRole, line)) / 2, y, line,
                               kMessageRole, design::color::kBlack);
            y += line_height;
        }
        y += kLineGap * 2;
        start = end + 1;
    }
}

}  // namespace

int ReaderLibraryVisibleRows(int portrait_width, int portrait_height)
{
    (void)portrait_width;
    const int bottom = FooterTop(portrait_height) - kFooterTopGap;
    return std::max(1, (bottom - LibraryListTop()) / kLibraryRowHeight);
}

void DrawReaderPage(uint8_t* framebuffer,
                    int raw_width,
                    int raw_height,
                    int portrait_width,
                    int portrait_height,
                    const ReaderPageState& state,
                    const StatusBarState& status_bar_state,
                    const GlobalFooterState& footer_state)
{
    if (framebuffer == nullptr) {
        return;
    }
    FillPortraitRect(framebuffer,
                     raw_width,
                     raw_height,
                     portrait_width,
                     portrait_height,
                     {0, 0, portrait_width, portrait_height},
                     design::color::kWhite);
    DrawStatusBar(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                  status_bar_state);

    if (state.mode == ReaderPageMode::kPin) {
        DrawPinView(framebuffer, raw_width, raw_height, portrait_width, portrait_height, state);
        DrawGlobalFooter(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                         footer_state);
        return;
    }

    if (state.mode == ReaderPageMode::kStory) {
        DrawStoryView(framebuffer, raw_width, raw_height, portrait_width, portrait_height, state);
        return;
    }

    if (state.mode == ReaderPageMode::kReading) {
        const ReaderTextMetrics metrics =
            ReaderTextMetricsFor(portrait_width, portrait_height, state.text_size);
        for (size_t i = 0; i < state.lines.size(); ++i) {
            const ReaderPageLine& line = state.lines[i];
            if (line.text.empty()) {
                continue;
            }
            DrawTypographyText(framebuffer,
                               raw_width,
                               raw_height,
                               portrait_width,
                               portrait_height,
                               metrics.left + (line.indent ? metrics.indent : 0),
                               metrics.top + static_cast<int>(i) * metrics.line_height,
                               line.text,
                               metrics.role,
                               design::color::kBlack);
        }

        // Bottom line: book name on the left, page number on the right.
        const int info_y = InfoLineTop(portrait_height);
        FillPortraitRect(framebuffer,
                         raw_width,
                         raw_height,
                         portrait_width,
                         portrait_height,
                         {metrics.left, info_y - (kInfoGap / 2), metrics.width, 1},
                         design::color::kBlack);
        const int page_width = MeasureText(kInfoRole, state.page_label);
        DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                           metrics.left + metrics.width - page_width, info_y, state.page_label,
                           kInfoRole, design::color::kBlack);
        DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                           metrics.left, info_y, state.book_label, kInfoRole,
                           design::color::kBlack);
        return;
    }

    // Library
    const int title_y = StatusBarHeight() + design::spacing::k16;
    DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                       kLibrarySideInset, title_y, state.title_text, kLibraryTitleRole,
                       design::color::kBlack);
    const int list_width = portrait_width - (2 * kLibrarySideInset);
    if (state.more_above || state.more_below) {
        // Scroll hint on the title line (the font has no arrow glyphs).
        const char* hint = state.more_below ? "suite plus bas" : "début plus haut";
        const int hint_width = MeasureText(kInfoRole, hint);
        DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                           kLibrarySideInset + list_width - hint_width,
                           title_y + (LineHeight(kLibraryTitleRole) - LineHeight(kInfoRole)) / 2,
                           hint, kInfoRole, design::color::kBlack);
    }

    int y = LibraryListTop();
    MenuItemStyle row_style = {};
    row_style.role = kLibraryRowRole;
    row_style.width = list_width;
    row_style.height = kLibraryRowHeight;
    for (size_t i = 0; i < state.items.size(); ++i) {
        const MenuItemState& item = state.items[i];
        DrawMenuItem(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                     kLibrarySideInset, y, item, row_style);
        if (i < state.item_checks.size() && state.item_checks[i] >= 0) {
            CheckboxStyle box_style = {};
            const int box_x = kLibrarySideInset + list_width - box_style.size -
                              design::spacing::k12;
            const int box_y = y + (kLibraryRowHeight - box_style.size) / 2;
            DrawCheckbox(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                         box_x, box_y, {state.item_checks[i] == 1, item.selected}, box_style);
        }
        y += kLibraryRowHeight;
    }

    if (!state.message_text.empty()) {
        // Paragraphs separated by '\n', each wrapped to the list width.
        const int line_height = LineHeight(kMessageRole) + kLineGap;
        int message_y = y + design::spacing::k16;
        size_t start = 0;
        while (start <= state.message_text.size()) {
            size_t end = state.message_text.find('\n', start);
            if (end == std::string::npos) {
                end = state.message_text.size();
            }
            const std::string paragraph = state.message_text.substr(start, end - start);
            for (const std::string& line : WrapTextToWidth(kMessageRole, paragraph, list_width)) {
                DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width,
                                   portrait_height, kLibrarySideInset, message_y, line,
                                   kMessageRole, design::color::kBlack);
                message_y += line_height;
            }
            message_y += kLineGap * 2;
            start = end + 1;
        }
    }

    DrawGlobalFooter(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                     footer_state);
}

}  // namespace epaper_ui
