#include "book_service.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>

#include "book_text_builder.h"
#include "epub_reader.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "storage_service.h"

namespace book_service {
namespace {

constexpr const char* kTag = "BookService";
// Plenty for a long novel (Les Misérables is about 3 MB of text) while leaving PSRAM
// for the rest of the firmware.
constexpr size_t kMaxTextSize = 4 * 1024 * 1024;
constexpr size_t kMaxTextFileSize = 6 * 1024 * 1024;

// The SD card's FAT driver returns names in code page 437 (CONFIG_FATFS_CODEPAGE=437).
// Upper half of CP437 -> Unicode, for showing accented file names.
constexpr uint16_t kCp437High[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8,
    0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5, 0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2,
    0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192, 0x00E1,
    0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310, 0x00AC, 0x00BD,
    0x00BC, 0x00A1, 0x00AB, 0x00BB, 0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562,
    0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510, 0x2514, 0x2534,
    0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560,
    0x2550, 0x256C, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B,
    0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580, 0x03B1, 0x00DF, 0x0393,
    0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4, 0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6,
    0x03B5, 0x2229, 0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248, 0x00B0,
    0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0,
};

// Windows-1252 0x80..0x9F (used when a .txt file is not valid UTF-8).
constexpr uint16_t kCp1252Low[32] = {
    0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
    0x2039, 0x0152, 0,      0x017D, 0,      0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
    0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178,
};

void AppendUtf8(std::string* out, uint32_t codepoint)
{
    if (codepoint < 0x80) {
        out->push_back(static_cast<char>(codepoint));
    } else if (codepoint < 0x800) {
        out->push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
        out->push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    } else {
        out->push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
        out->push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
}

std::string DisplayNameFromFileName(const std::string& file_name)
{
    const size_t dot = file_name.rfind('.');
    const std::string stem = dot == std::string::npos ? file_name : file_name.substr(0, dot);
    std::string display;
    for (const char c : stem) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte >= 0x80) {
            AppendUtf8(&display, kCp437High[byte - 0x80]);
        } else if (c == '_') {
            display.push_back(' ');
        } else {
            display.push_back(c);
        }
    }
    return display;
}

bool HasExtension(const std::string& name, const char* extension)
{
    const size_t length = std::strlen(extension);
    if (name.size() <= length) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        if (std::tolower(static_cast<unsigned char>(name[name.size() - length + i])) !=
            extension[i]) {
            return false;
        }
    }
    return true;
}

bool IsValidUtf8(const char* data, size_t size)
{
    size_t i = 0;
    while (i < size) {
        const unsigned char lead = static_cast<unsigned char>(data[i]);
        size_t length = 1;
        if (lead < 0x80) {
            length = 1;
        } else if ((lead & 0xE0) == 0xC0) {
            length = 2;
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
        } else {
            return false;
        }
        if (i + length > size) {
            return false;
        }
        for (size_t k = 1; k < length; ++k) {
            if ((static_cast<unsigned char>(data[i + k]) & 0xC0) != 0x80) {
                return false;
            }
        }
        i += length;
    }
    return true;
}

struct PsramDeleter {
    void operator()(void* pointer) const { heap_caps_free(pointer); }
};

// Plain-text books. Project Gutenberg style files hard-wrap lines at ~70 columns and
// separate paragraphs with a blank line; others put one paragraph per line. Blank lines
// tell them apart.
esp_err_t AppendPlainText(FILE* file, BookTextBuilder* builder)
{
    if (std::fseek(file, 0, SEEK_END) != 0) {
        return ESP_FAIL;
    }
    const long file_size = std::ftell(file);
    if (file_size <= 0) {
        return ESP_ERR_INVALID_SIZE;
    }
    const size_t size = std::min(static_cast<size_t>(file_size), kMaxTextFileSize);
    std::unique_ptr<char, PsramDeleter> raw(
        static_cast<char*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    if (!raw) {
        return ESP_ERR_NO_MEM;
    }
    if (std::fseek(file, 0, SEEK_SET) != 0 || std::fread(raw.get(), 1, size, file) != size) {
        return ESP_FAIL;
    }

    const char* data = raw.get();
    size_t length = size;
    if (length >= 3 && std::memcmp(data, "\xEF\xBB\xBF", 3) == 0) {
        data += 3;
        length -= 3;
    }
    const bool utf8 = IsValidUtf8(data, length);

    size_t lines = 0;
    size_t blank_lines = 0;
    bool line_has_text = false;
    for (size_t i = 0; i < length; ++i) {
        if (data[i] == '\n') {
            ++lines;
            if (!line_has_text) {
                ++blank_lines;
            }
            line_has_text = false;
        } else if (data[i] != '\r' && data[i] != ' ' && data[i] != '\t') {
            line_has_text = true;
        }
    }
    const bool hard_wrapped = lines > 0 && blank_lines * 5 >= lines;
    ESP_LOGI(kTag, "Text file: %u bytes, %s, %u lines (%u blank) -> %s", static_cast<unsigned>(length),
             utf8 ? "UTF-8" : "Windows-1252", static_cast<unsigned>(lines),
             static_cast<unsigned>(blank_lines), hard_wrapped ? "wrapped paragraphs" : "one per line");

    int consecutive_newlines = 0;
    for (size_t i = 0; i < length; ++i) {
        const char c = data[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            ++consecutive_newlines;
            if (!hard_wrapped) {
                builder->BreakParagraph();
            } else if (consecutive_newlines == 1) {
                builder->AddSpace();
            } else if (consecutive_newlines == 2) {
                builder->BreakParagraph();
            } else if (consecutive_newlines >= 4) {
                builder->BreakSection();
            }
            continue;
        }
        if (c == ' ' || c == '\t') {
            builder->AddSpace();
            continue;
        }
        if (consecutive_newlines >= 3 && !hard_wrapped) {
            builder->BreakSection();
        }
        consecutive_newlines = 0;
        const unsigned char byte = static_cast<unsigned char>(c);
        if (utf8 || byte < 0x80) {
            builder->AddByte(c);
        } else if (byte < 0xA0) {
            const uint16_t codepoint = kCp1252Low[byte - 0x80];
            if (codepoint != 0) {
                builder->AddCodepoint(codepoint);
            }
        } else {
            builder->AddCodepoint(byte);
        }
        if (builder->truncated() || builder->failed()) {
            break;
        }
    }
    return ESP_OK;
}

}  // namespace

BookText::~BookText()
{
    Reset();
}

BookText::BookText(BookText&& other) noexcept
    : chapters(std::move(other.chapters)), data_(other.data_), size_(other.size_)
{
    other.data_ = nullptr;
    other.size_ = 0;
}

BookText& BookText::operator=(BookText&& other) noexcept
{
    if (this != &other) {
        Reset();
        chapters = std::move(other.chapters);
        data_ = other.data_;
        size_ = other.size_;
        other.data_ = nullptr;
        other.size_ = 0;
    }
    return *this;
}

void BookText::Adopt(char* data, size_t size)
{
    Reset();
    data_ = data;
    size_ = size;
}

void BookText::Reset()
{
    chapters.clear();
    heap_caps_free(data_);
    data_ = nullptr;
    size_ = 0;
}

std::string DisplayNameForFile(const std::string& file_name)
{
    return DisplayNameFromFileName(file_name);
}

std::string BooksFolderPath()
{
    return std::string(storage_service::MountPoint()) + "/" + kBooksFolderName;
}

esp_err_t ListBooks(std::vector<BookEntry>* books)
{
    if (books == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    books->clear();
    if (!storage_service::IsMounted() || storage_service::IsUsbModeActive()) {
        return ESP_ERR_INVALID_STATE;
    }
    const std::string folder = BooksFolderPath();
    DIR* dir = opendir(folder.c_str());
    if (dir == nullptr) {
        // First use: create the folder so it shows up when the card is opened on a computer.
        if (mkdir(folder.c_str(), 0775) != 0) {
            ESP_LOGW(kTag, "Cannot create %s", folder.c_str());
            return ESP_FAIL;
        }
        ESP_LOGI(kTag, "Created %s", folder.c_str());
        return ESP_OK;
    }
    while (const dirent* entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name.empty() || name[0] == '.') {
            continue;
        }
        BookEntry book = {};
        if (HasExtension(name, ".epub")) {
            book.format = BookFormat::kEpub;
        } else if (HasExtension(name, ".txt")) {
            book.format = BookFormat::kText;
        } else {
            continue;
        }
        book.file_name = name;
        book.display_name = DisplayNameFromFileName(name);
        struct stat info = {};
        if (stat((folder + "/" + name).c_str(), &info) == 0) {
            book.size_bytes = static_cast<uint32_t>(info.st_size);
        }
        books->push_back(std::move(book));
    }
    closedir(dir);
    std::sort(books->begin(), books->end(), [](const BookEntry& a, const BookEntry& b) {
        return a.display_name < b.display_name;
    });
    ESP_LOGI(kTag, "%u book(s) in %s", static_cast<unsigned>(books->size()), folder.c_str());
    return ESP_OK;
}

esp_err_t DeleteBook(const BookEntry& book)
{
    if (book.file_name.empty() || book.file_name.find('/') != std::string::npos) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!storage_service::IsMounted() || storage_service::IsUsbModeActive()) {
        return ESP_ERR_INVALID_STATE;
    }
    const std::string path = BooksFolderPath() + "/" + book.file_name;
    if (std::remove(path.c_str()) != 0) {
        ESP_LOGW(kTag, "Cannot delete %s", path.c_str());
        return ESP_FAIL;
    }
    ESP_LOGI(kTag, "Deleted %s", path.c_str());
    return ESP_OK;
}

namespace {

// First paragraph at `offset` (section breaks skipped), cut to a short title.
std::string ParagraphAt(std::string_view text, uint32_t offset)
{
    size_t pos = std::min<size_t>(offset, text.size());
    while (pos < text.size() && text[pos] == '\n') {
        ++pos;
    }
    const size_t end = text.find('\n', pos);
    return std::string(text.substr(pos, (end == std::string_view::npos ? text.size() : end) - pos));
}

bool StartsWithWord(std::string_view line, std::string_view word)
{
    return line.size() > word.size() && line.compare(0, word.size(), word) == 0 &&
           (line[word.size()] == ' ' || line[word.size()] == '.' || line[word.size()] == ':');
}

// Lines that look like a chapter heading in a plain text book.
bool LooksLikeHeading(std::string_view line)
{
    if (line.empty() || line.size() > 80) {
        return false;
    }
    static constexpr std::string_view kWords[] = {
        "Chapitre", "CHAPITRE", "Chapter", "CHAPTER", "Partie", "PARTIE",
        "Livre",    "LIVRE",    "Prologue", "PROLOGUE", "Épilogue", "ÉPILOGUE",
    };
    for (const std::string_view word : kWords) {
        if (line == word || StartsWithWord(line, word)) {
            return true;
        }
    }
    return false;
}

// Fills missing titles, drops entries past the text, and falls back to heading detection
// when the book had no table of contents.
void FinishChapters(std::string_view text, std::vector<BookChapter>* chapters)
{
    std::vector<BookChapter> kept;
    for (BookChapter& chapter : *chapters) {
        if (chapter.offset >= text.size()) {
            continue;
        }
        if (chapter.title.empty()) {
            chapter.title = ParagraphAt(text, chapter.offset);
        }
        if (!chapter.title.empty()) {
            kept.push_back(std::move(chapter));
        }
    }
    if (kept.size() < 2) {
        kept.clear();
        size_t pos = 0;
        while (pos < text.size()) {
            const size_t end = text.find('\n', pos);
            const size_t stop = end == std::string_view::npos ? text.size() : end;
            const std::string_view line = text.substr(pos, stop - pos);
            if (LooksLikeHeading(line)) {
                kept.push_back({std::string(line), static_cast<uint32_t>(pos)});
            }
            pos = stop + 1;
        }
        if (kept.size() < 2) {
            kept.clear();
        }
    }
    *chapters = std::move(kept);
}

}  // namespace

esp_err_t LoadBook(const BookEntry& book, BookText* text)
{
    if (text == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    text->Reset();
    if (!storage_service::IsMounted() || storage_service::IsUsbModeActive()) {
        return ESP_ERR_INVALID_STATE;
    }
    const std::string path = BooksFolderPath() + "/" + book.file_name;
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        ESP_LOGW(kTag, "Cannot open %s", path.c_str());
        return ESP_ERR_NOT_FOUND;
    }
    BookTextBuilder builder(kMaxTextSize);
    std::vector<BookChapter> chapters;
    const esp_err_t err = book.format == BookFormat::kEpub
                              ? AppendEpubText(file, &builder, &chapters)
                              : AppendPlainText(file, &builder);
    std::fclose(file);
    if (builder.failed()) {
        return ESP_ERR_NO_MEM;
    }
    if (err != ESP_OK) {
        return err;
    }
    if (builder.truncated()) {
        ESP_LOGW(kTag, "Book truncated to %u bytes", static_cast<unsigned>(kMaxTextSize));
    }
    builder.TakeText(text);
    FinishChapters(text->view(), &chapters);
    text->chapters = std::move(chapters);
    ESP_LOGI(kTag, "Loaded \"%s\": %u bytes of text, %u chapters", book.display_name.c_str(),
             static_cast<unsigned>(text->size()), static_cast<unsigned>(text->chapters.size()));
    return text->empty() ? ESP_ERR_NOT_FOUND : ESP_OK;
}

}  // namespace book_service
