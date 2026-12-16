#ifndef BOOK_HTML_TEXT_H_
#define BOOK_HTML_TEXT_H_

#include <cstddef>

#include "book_text_builder.h"

namespace book_service {

// Appends the readable text of an (X)HTML document: block elements become paragraph
// breaks, headings become section breaks, <head>/<style>/<script> are skipped and
// character entities are decoded.
void AppendHtmlText(const char* html, size_t length, BookTextBuilder* builder);

}  // namespace book_service

#endif  // BOOK_HTML_TEXT_H_
