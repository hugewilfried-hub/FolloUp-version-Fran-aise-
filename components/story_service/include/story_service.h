#ifndef STORY_SERVICE_H_
#define STORY_SERVICE_H_

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "esp_err.h"

// Story box ("Histoires"): interactive audio stories in the open STUdio pack format.
//
// A pack is a .zip holding story.json plus an assets/ folder (images and sounds). Packs
// are dropped in the SD card's "Histoires" folder; the first time one is opened it is
// unzipped next to the archive (folder of the same name), and played from that folder.
// A folder that already holds a story.json (unzipped on a computer) works as is.
//
// story.json (STUdio "archive" format):
//   stageNodes[]: uuid, squareOne, image, audio, okTransition, homeTransition,
//                 controlSettings {wheel, ok, home, pause, autoplay}
//   actionNodes[]: id, options[] (stage uuids)
//   transitions:  {actionNode: <action id>, optionIndex: <n, or -1 for a random option>}
// Encrypted packs from the official store are not supported.
namespace story_service {

inline constexpr const char* kStoriesFolderName = "Histoires";

struct StoryEntry {
    std::string folder_name;   // unzipped folder ("" when only the .zip exists)
    std::string zip_name;      // archive file name ("" when there is only a folder)
    std::string display_name;  // UTF-8 title for the screen
    bool installed = false;    // folder with a story.json
};

struct StoryTransition {
    int action = -1;  // index into StoryPack::actions, -1 = none
    int option = 0;   // index into the action's options, -1 = random
};

struct StoryStage {
    std::string image;  // asset file name, "" = none
    std::string audio;  // asset file name, "" = none
    StoryTransition ok = {};
    StoryTransition home = {};
    bool wheel = false;
    bool ok_enabled = false;
    bool home_enabled = false;
    bool pause = false;
    bool autoplay = false;
};

struct StoryAction {
    std::vector<int> options;  // indexes into StoryPack::stages
};

struct StoryPack {
    std::string title;
    std::string folder_path;  // absolute path of the unzipped pack
    std::vector<StoryStage> stages;  // stages[0] is the pack's first stage (squareOne)
    std::vector<StoryAction> actions;
};

// 1-bit picture ready for the e-paper (1 = black), rows packed MSB first.
struct StoryBitmap {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> bits;

    bool Black(int x, int y) const
    {
        const int stride = (width + 7) / 8;
        return (bits[static_cast<size_t>(y * stride + x / 8)] >> (7 - (x % 8))) & 1;
    }
};

// Absolute path of the stories folder ("/sdcard/Histoires").
std::string StoriesFolderPath();

// Lists the packs, sorted by name. Creates the folder when it does not exist yet.
// Returns ESP_ERR_INVALID_STATE when the SD card is not mounted (absent, or lent to USB).
esp_err_t ListStories(std::vector<StoryEntry>* stories);

// Unzips the entry's archive into its folder (slow: call it from a worker). `progress`
// receives a percentage now and then. On success the entry is updated to installed.
esp_err_t InstallStory(StoryEntry* entry, const std::function<void(int)>& progress);

// Reads and checks the pack's story.json.
esp_err_t LoadStory(const StoryEntry& entry, StoryPack* pack);

// Absolute path of an asset of the pack.
std::string AssetPath(const StoryPack& pack, const std::string& asset);

// Decodes a PNG, JPEG or BMP picture and fits it (keeping its proportions) into
// max_width x max_height, dithered to black and white.
esp_err_t LoadPicture(const std::string& path, int max_width, int max_height,
                      StoryBitmap* bitmap);

}  // namespace story_service

#endif  // STORY_SERVICE_H_
