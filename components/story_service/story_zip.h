#ifndef STORY_ZIP_H_
#define STORY_ZIP_H_

#include <functional>
#include <string>

#include "esp_err.h"

namespace story_service {

// Unzips `zip_path` into `folder` (created if needed). Sub-folders are created as they
// appear; story.json is written last, so its presence means the whole pack is there.
// Only "stored" and "deflate" entries are supported.
esp_err_t ExtractZip(const std::string& zip_path, const std::string& folder,
                     const std::function<void(int)>& progress);

}  // namespace story_service

#endif  // STORY_ZIP_H_
