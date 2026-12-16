#ifndef BOOK_TEXT_BUILDER_H_
#define BOOK_TEXT_BUILDER_H_

#include <cstddef>
#include <cstdint>

#include "book_service.h"

namespace book_service {

// Accumulates reading text in PSRAM while normalising whitespace: runs of spaces collapse
// to one, paragraphs never start or end with a space, and paragraph / section breaks are
// emitted once however many are requested in a row.
class BookTextBuilder {
public:
    explicit BookTextBuilder(size_t max_size);
    ~BookTextBuilder();
    BookTextBuilder(const BookTextBuilder&) = delete;
    BookTextBuilder& operator=(const BookTextBuilder&) = delete;

    // Appends UTF-8 bytes (no whitespace handling inside: callers send spaces separately).
    void AddBytes(const char* bytes, size_t length);
    void AddByte(char byte) { AddBytes(&byte, 1); }
    void AddCodepoint(uint32_t codepoint);
    void AddSpace();
    void BreakParagraph();
    void BreakSection();

    bool truncated() const { return truncated_; }
    bool failed() const { return failed_; }
    size_t size() const { return size_; }

    // Hands the text over (trailing breaks removed). The builder is empty afterwards.
    void TakeText(BookText* text);

private:
    enum class Pending : uint8_t { kNone, kSpace, kParagraph, kSection };

    void Flush();
    void Raw(const char* bytes, size_t length);

    char* data_ = nullptr;
    size_t size_ = 0;
    size_t capacity_ = 0;
    size_t max_size_ = 0;
    Pending pending_ = Pending::kNone;
    bool truncated_ = false;
    bool failed_ = false;
};

}  // namespace book_service

#endif  // BOOK_TEXT_BUILDER_H_
