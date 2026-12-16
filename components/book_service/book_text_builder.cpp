#include "book_text_builder.h"

#include <algorithm>
#include <cstring>

#include "esp_heap_caps.h"

namespace book_service {

BookTextBuilder::BookTextBuilder(size_t max_size) : max_size_(max_size) {}

BookTextBuilder::~BookTextBuilder()
{
    heap_caps_free(data_);
}

void BookTextBuilder::Raw(const char* bytes, size_t length)
{
    if (failed_ || truncated_ || length == 0) {
        return;
    }
    if (size_ + length > max_size_) {
        truncated_ = true;
        return;
    }
    if (size_ + length > capacity_) {
        size_t new_capacity = std::max<size_t>(capacity_ * 2, 64 * 1024);
        new_capacity = std::max(new_capacity, size_ + length);
        new_capacity = std::min(new_capacity, max_size_);
        char* grown = static_cast<char*>(
            heap_caps_realloc(data_, new_capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (grown == nullptr) {
            failed_ = true;
            return;
        }
        data_ = grown;
        capacity_ = new_capacity;
    }
    std::memcpy(data_ + size_, bytes, length);
    size_ += length;
}

void BookTextBuilder::Flush()
{
    const Pending pending = pending_;
    pending_ = Pending::kNone;
    if (size_ == 0) {
        return;  // nothing before the first word: drop leading spaces and breaks
    }
    switch (pending) {
        case Pending::kSpace:
            Raw(" ", 1);
            break;
        case Pending::kParagraph:
            Raw("\n", 1);
            break;
        case Pending::kSection:
            Raw("\n\n", 2);
            break;
        case Pending::kNone:
        default:
            break;
    }
}

void BookTextBuilder::AddBytes(const char* bytes, size_t length)
{
    if (length == 0) {
        return;
    }
    Flush();
    Raw(bytes, length);
}

void BookTextBuilder::AddCodepoint(uint32_t codepoint)
{
    char utf8[4] = {};
    size_t length = 0;
    if (codepoint < 0x80) {
        utf8[0] = static_cast<char>(codepoint);
        length = 1;
    } else if (codepoint < 0x800) {
        utf8[0] = static_cast<char>(0xC0 | (codepoint >> 6));
        utf8[1] = static_cast<char>(0x80 | (codepoint & 0x3F));
        length = 2;
    } else if (codepoint < 0x10000) {
        utf8[0] = static_cast<char>(0xE0 | (codepoint >> 12));
        utf8[1] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
        utf8[2] = static_cast<char>(0x80 | (codepoint & 0x3F));
        length = 3;
    } else if (codepoint < 0x110000) {
        utf8[0] = static_cast<char>(0xF0 | (codepoint >> 18));
        utf8[1] = static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
        utf8[2] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
        utf8[3] = static_cast<char>(0x80 | (codepoint & 0x3F));
        length = 4;
    }
    AddBytes(utf8, length);
}

void BookTextBuilder::AddSpace()
{
    if (pending_ == Pending::kNone) {
        pending_ = Pending::kSpace;
    }
}

void BookTextBuilder::BreakParagraph()
{
    if (pending_ != Pending::kSection) {
        pending_ = Pending::kParagraph;
    }
}

void BookTextBuilder::BreakSection()
{
    pending_ = Pending::kSection;
}

void BookTextBuilder::TakeText(BookText* text)
{
    pending_ = Pending::kNone;
    if (text != nullptr) {
        text->Adopt(data_, size_);
    } else {
        heap_caps_free(data_);
    }
    data_ = nullptr;
    size_ = 0;
    capacity_ = 0;
}

}  // namespace book_service
