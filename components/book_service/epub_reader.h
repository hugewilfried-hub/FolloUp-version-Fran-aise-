#ifndef BOOK_EPUB_READER_H_
#define BOOK_EPUB_READER_H_

#include <cstdio>
#include <vector>

#include "book_text_builder.h"
#include "esp_err.h"

namespace book_service {

// Reads the chapters of an EPUB (a ZIP archive) in spine order into `builder`, and its table
// of contents into `chapters` (offsets in the builder's text; a title may be empty when the
// book has no table of contents: the caller then uses the chapter's first line).
esp_err_t AppendEpubText(FILE* file, BookTextBuilder* builder, std::vector<BookChapter>* chapters);

}  // namespace book_service

#endif  // BOOK_EPUB_READER_H_
