#ifndef EPAPER_UI_READER_PAGE_H_
#define EPAPER_UI_READER_PAGE_H_

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "design_tokens.h"
#include "epaper_ui/global_footer.h"
#include "epaper_ui/menu_item.h"
#include "epaper_ui/overlay_geometry.h"
#include "epaper_ui/status_bar.h"

namespace epaper_ui {

// ---- Text layout -------------------------------------------------------------------
// Reading text is UTF-8 with one paragraph per line ('\n'); an empty line ("\n\n") marks a
// section break. The layout wraps words to the page width; a word too long for a line is
// cut between characters. Paragraphs start with an indent, except after a section break.

// Values are stored in NVS: keep them stable (kSmall / kXLarge came later).
enum class ReaderTextSize : uint8_t {
    kNormal = 0,
    kLarge = 1,
    kSmall = 2,
    kXLarge = 3,
};

struct ReaderTextMetrics {
    design::TypographyRole role = design::TypographyRole::kBody;
    int left = 0;
    int top = 0;
    int width = 0;
    int line_height = 0;
    int max_lines = 0;
    int indent = 0;
};

struct ReaderTextLine {
    uint32_t start = 0;
    uint32_t length = 0;
    bool indent = false;
};

ReaderTextMetrics ReaderTextMetricsFor(int portrait_width,
                                       int portrait_height,
                                       ReaderTextSize size);

// Lays out the page that starts at `start` and returns where the next page starts
// (text.size() at the end). `lines` (optional) receives the page's lines.
uint32_t LayoutReaderPage(std::string_view text,
                          uint32_t start,
                          const ReaderTextMetrics& metrics,
                          std::vector<ReaderTextLine>* lines);

// ---- Page contract -----------------------------------------------------------------

enum class ReaderPageMode : uint8_t {
    kLibrary = 0,  // list of books (with the global footer)
    kReading,      // a page of a book, full screen
    kStory,        // story box: a story's picture and its controls, full screen
    kPin,          // code entry: title, message and 4 digit boxes, with the footer
};

// Black-and-white picture (1 = black), rows packed MSB first.
struct ReaderPicture {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> bits;
};

struct ReaderPageLine {
    std::string text = {};
    bool indent = false;

    bool operator==(const ReaderPageLine& other) const = default;
};

struct ReaderPageState {
    ReaderPageMode mode = ReaderPageMode::kLibrary;

    // Library
    std::string title_text = {};
    std::vector<MenuItemState> items = {};  // visible window of the list
    // Multi-selection: one entry per item, -1 = no checkbox, 0 = empty, 1 = checked.
    std::vector<int8_t> item_checks = {};
    bool more_above = false;
    bool more_below = false;
    std::string message_text = {};  // shown instead of / under the list (empty folder, errors)

    // Reading
    ReaderTextSize text_size = ReaderTextSize::kNormal;
    std::vector<ReaderPageLine> lines = {};
    std::string book_label = {};
    std::string page_label = {};

    // Story (book_label = story title, page_label = status such as "Pause")
    std::shared_ptr<const ReaderPicture> picture = {};
    std::string story_hint = {};

    // Code entry (title_text, message_text): one slot per digit, -1 = empty, -2 = typed but
    // hidden, 0..9 = the digit being chosen. pin_focus = the slot being chosen.
    std::vector<int> pin_slots = {};
    int pin_focus = -1;

    bool operator==(const ReaderPageState& other) const = default;
};

// How many library rows fit on screen (the runtime scrolls its window by this much).
int ReaderLibraryVisibleRows(int portrait_width, int portrait_height);

void DrawReaderPage(uint8_t* framebuffer,
                    int raw_width,
                    int raw_height,
                    int portrait_width,
                    int portrait_height,
                    const ReaderPageState& state,
                    const StatusBarState& status_bar_state,
                    const GlobalFooterState& footer_state);

}  // namespace epaper_ui

#endif  // EPAPER_UI_READER_PAGE_H_
