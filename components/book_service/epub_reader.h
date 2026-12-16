#ifndef BOOK_EPUB_READER_H_
#define BOOK_EPUB_READER_H_

#include <cstdio>

#include "book_text_builder.h"
#include "esp_err.h"

namespace book_service {

// Reads the chapters of an EPUB (a ZIP archive) in spine order into `builder`.
esp_err_t AppendEpubText(FILE* file, BookTextBuilder* builder);

}  // namespace book_service

#endif  // BOOK_EPUB_READER_H_
