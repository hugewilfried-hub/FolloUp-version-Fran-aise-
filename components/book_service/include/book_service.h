#ifndef BOOK_SERVICE_H_
#define BOOK_SERVICE_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "esp_err.h"

// Books for the e-reader: lists the .epub / .txt files in the SD card's "Livres" folder and
// turns one into plain reading text. The text is UTF-8 with one paragraph per line ('\n');
// an empty line ("\n\n") marks a section break (chapter start, heading). It lives in PSRAM.
//
// EPUB support is text-only: the spine's XHTML documents are unzipped (stored or deflate,
// via the ROM inflater) and stripped of markup; images and styles are ignored. DRM-protected
// books cannot be read.
namespace book_service {

inline constexpr const char* kBooksFolderName = "Livres";

enum class BookFormat : uint8_t {
    kText,
    kEpub,
};

struct BookEntry {
    std::string file_name;     // name as returned by the SD card (used to open the file)
    std::string display_name;  // UTF-8 name without extension, for the screen
    BookFormat format = BookFormat::kText;
    uint32_t size_bytes = 0;
};

// A chapter of a loaded book: its title and where it starts in the text (byte offset; the
// text there may begin with the '\n' of a section break).
struct BookChapter {
    std::string title;
    uint32_t offset = 0;
};

// Text of a loaded book, in a PSRAM buffer. Move-only.
class BookText {
public:
    BookText() = default;
    ~BookText();
    BookText(const BookText&) = delete;
    BookText& operator=(const BookText&) = delete;
    BookText(BookText&& other) noexcept;
    BookText& operator=(BookText&& other) noexcept;

    std::string_view view() const { return {data_ == nullptr ? "" : data_, size_}; }
    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }

    // Takes ownership of a heap_caps buffer.
    void Adopt(char* data, size_t size);
    void Reset();

    // Table of contents, in reading order (EPUB table of contents, or "Chapitre …" headings
    // found in the text). Empty when the book has none.
    std::vector<BookChapter> chapters;

private:
    char* data_ = nullptr;
    size_t size_ = 0;
};

// Full path of the books folder on the SD card ("/sdcard/Livres").
std::string BooksFolderPath();

// UTF-8 name for the screen from a FAT file name (code page 437), without extension and
// with '_' shown as spaces. Shared with the story box.
std::string DisplayNameForFile(const std::string& file_name);

// Lists the books, sorted by name. Creates the folder when it does not exist yet.
// Returns ESP_ERR_INVALID_STATE when the SD card is not mounted (absent, or lent to USB).
esp_err_t ListBooks(std::vector<BookEntry>* books);

// Loads and converts a book. Slow for big EPUBs (a few seconds): call it from a worker.
esp_err_t LoadBook(const BookEntry& book, BookText* text);

// Deletes the book's file from the SD card (permanently).
esp_err_t DeleteBook(const BookEntry& book);

}  // namespace book_service

#endif  // BOOK_SERVICE_H_
