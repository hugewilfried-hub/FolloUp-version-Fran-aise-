#include "story_service.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>

#include "book_service.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "storage_service.h"
#include "story_zip.h"

namespace story_service {
namespace {

constexpr const char* kTag = "Stories";
constexpr const char* kTitleCacheName = "titre.txt";
constexpr size_t kMaxStoryJsonBytes = 2 * 1024 * 1024;

bool HasZipExtension(const std::string& name)
{
    if (name.size() <= 4) {
        return false;
    }
    std::string ext = name.substr(name.size() - 4);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".zip";
}

bool FileExists(const std::string& path)
{
    struct stat info = {};
    return stat(path.c_str(), &info) == 0;
}

bool IsFolder(const std::string& path)
{
    struct stat info = {};
    return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

std::string ReadSmallText(const std::string& path)
{
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return {};
    }
    char buffer[160] = {};
    const size_t read = std::fread(buffer, 1, sizeof(buffer) - 1, file);
    std::fclose(file);
    std::string text(buffer, read);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
        text.pop_back();
    }
    return text;
}

void WriteSmallText(const std::string& path, const std::string& text)
{
    FILE* file = std::fopen(path.c_str(), "wb");
    if (file != nullptr) {
        std::fwrite(text.data(), 1, text.size(), file);
        std::fclose(file);
    }
}

// Pack titles often come from file names ("Mon_histoire"): show them as words.
std::string CleanTitle(const std::string& raw)
{
    std::string title;
    for (const char c : raw) {
        const char shown = c == '_' ? ' ' : c;
        if (shown == ' ' && (title.empty() || title.back() == ' ')) {
            continue;
        }
        title.push_back(shown);
    }
    while (!title.empty() && title.back() == ' ') {
        title.pop_back();
    }
    return title;
}

bool CardReady()
{
    return storage_service::IsMounted() && !storage_service::IsUsbModeActive();
}

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};

std::string JsonString(const cJSON* object, const char* key)
{
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) && item->valuestring != nullptr ? item->valuestring : "";
}

bool JsonBool(const cJSON* object, const char* key)
{
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(object, key));
}

}  // namespace

std::string StoriesFolderPath()
{
    return std::string(storage_service::MountPoint()) + "/" + kStoriesFolderName;
}

esp_err_t ListStories(std::vector<StoryEntry>* stories)
{
    if (stories == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    stories->clear();
    if (!CardReady()) {
        return ESP_ERR_INVALID_STATE;
    }
    const std::string root = StoriesFolderPath();
    DIR* dir = opendir(root.c_str());
    if (dir == nullptr) {
        if (mkdir(root.c_str(), 0775) != 0) {
            ESP_LOGW(kTag, "Cannot create %s", root.c_str());
            return ESP_FAIL;
        }
        ESP_LOGI(kTag, "Created %s", root.c_str());
        return ESP_OK;
    }
    std::map<std::string, StoryEntry> by_stem;
    while (const dirent* item = readdir(dir)) {
        const std::string name = item->d_name;
        if (name.empty() || name[0] == '.') {
            continue;
        }
        const std::string path = root + "/" + name;
        if (HasZipExtension(name)) {
            StoryEntry& entry = by_stem[name.substr(0, name.size() - 4)];
            entry.zip_name = name;
        } else if (IsFolder(path) && FileExists(path + "/story.json")) {
            StoryEntry& entry = by_stem[name];
            entry.folder_name = name;
            entry.installed = true;
        }
    }
    closedir(dir);

    for (auto& [stem, entry] : by_stem) {
        if (entry.installed) {
            entry.display_name =
                CleanTitle(ReadSmallText(root + "/" + entry.folder_name + "/" + kTitleCacheName));
        }
        if (entry.display_name.empty()) {
            // Folder names have no extension: add one so the helper keeps the whole name.
            entry.display_name = book_service::DisplayNameForFile(stem + ".x");
        }
        stories->push_back(entry);
    }
    std::sort(stories->begin(), stories->end(), [](const StoryEntry& a, const StoryEntry& b) {
        return a.display_name < b.display_name;
    });
    ESP_LOGI(kTag, "%u story pack(s) in %s", static_cast<unsigned>(stories->size()), root.c_str());
    return ESP_OK;
}

esp_err_t InstallStory(StoryEntry* entry, const std::function<void(int)>& progress)
{
    if (entry == nullptr || entry->zip_name.empty()) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!CardReady()) {
        return ESP_ERR_INVALID_STATE;
    }
    const std::string root = StoriesFolderPath();
    const std::string folder_name = entry->zip_name.substr(0, entry->zip_name.size() - 4);
    const esp_err_t err = ExtractZip(root + "/" + entry->zip_name, root + "/" + folder_name, progress);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "Cannot unzip %s: %s", entry->zip_name.c_str(), esp_err_to_name(err));
        return err;
    }
    entry->folder_name = folder_name;
    entry->installed = true;
    ESP_LOGI(kTag, "Installed %s", folder_name.c_str());
    return ESP_OK;
}

esp_err_t LoadStory(const StoryEntry& entry, StoryPack* pack)
{
    if (pack == nullptr || !entry.installed) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!CardReady()) {
        return ESP_ERR_INVALID_STATE;
    }
    *pack = {};
    pack->folder_path = StoriesFolderPath() + "/" + entry.folder_name;
    const std::string json_path = pack->folder_path + "/story.json";

    FILE* file = std::fopen(json_path.c_str(), "rb");
    if (file == nullptr) {
        return ESP_ERR_NOT_FOUND;
    }
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (size <= 0 || static_cast<size_t>(size) > kMaxStoryJsonBytes) {
        std::fclose(file);
        return ESP_ERR_INVALID_SIZE;
    }
    std::unique_ptr<char, void (*)(void*)> text(
        static_cast<char*>(heap_caps_malloc(static_cast<size_t>(size) + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
        heap_caps_free);
    if (!text) {
        std::fclose(file);
        return ESP_ERR_NO_MEM;
    }
    const size_t read = std::fread(text.get(), 1, static_cast<size_t>(size), file);
    std::fclose(file);
    text.get()[read] = '\0';

    std::unique_ptr<cJSON, JsonDeleter> root(cJSON_Parse(text.get()));
    text.reset();
    if (!root) {
        ESP_LOGW(kTag, "story.json is not valid JSON");
        return ESP_ERR_INVALID_RESPONSE;
    }
    const cJSON* stage_nodes = cJSON_GetObjectItemCaseSensitive(root.get(), "stageNodes");
    const cJSON* action_nodes = cJSON_GetObjectItemCaseSensitive(root.get(), "actionNodes");
    if (!cJSON_IsArray(stage_nodes) || cJSON_GetArraySize(stage_nodes) == 0) {
        ESP_LOGW(kTag, "story.json has no stageNodes (encrypted or another format?)");
        return ESP_ERR_NOT_SUPPORTED;
    }
    pack->title = CleanTitle(JsonString(root.get(), "title"));

    // Index the nodes by id first: transitions refer to them.
    std::map<std::string, int> stage_index;
    std::vector<const cJSON*> stage_json;
    const cJSON* node = nullptr;
    cJSON_ArrayForEach(node, stage_nodes)
    {
        // squareOne marks the first stage; keep it at index 0.
        if (JsonBool(node, "squareOne")) {
            stage_json.insert(stage_json.begin(), node);
        } else {
            stage_json.push_back(node);
        }
    }
    for (size_t i = 0; i < stage_json.size(); ++i) {
        stage_index[JsonString(stage_json[i], "uuid")] = static_cast<int>(i);
    }
    std::map<std::string, int> action_index;
    if (cJSON_IsArray(action_nodes)) {
        cJSON_ArrayForEach(node, action_nodes)
        {
            action_index[JsonString(node, "id")] = static_cast<int>(pack->actions.size());
            StoryAction action;
            const cJSON* options = cJSON_GetObjectItemCaseSensitive(node, "options");
            const cJSON* option = nullptr;
            cJSON_ArrayForEach(option, options)
            {
                if (cJSON_IsString(option)) {
                    const auto it = stage_index.find(option->valuestring);
                    if (it != stage_index.end()) {
                        action.options.push_back(it->second);
                    }
                }
            }
            pack->actions.push_back(std::move(action));
        }
    }

    auto read_transition = [&](const cJSON* stage, const char* key) {
        StoryTransition transition;
        const cJSON* item = cJSON_GetObjectItemCaseSensitive(stage, key);
        if (!cJSON_IsObject(item)) {
            return transition;
        }
        const auto it = action_index.find(JsonString(item, "actionNode"));
        if (it == action_index.end() || pack->actions[static_cast<size_t>(it->second)].options.empty()) {
            return transition;
        }
        transition.action = it->second;
        const cJSON* option = cJSON_GetObjectItemCaseSensitive(item, "optionIndex");
        transition.option = cJSON_IsNumber(option) ? option->valueint : 0;
        return transition;
    };

    for (const cJSON* json : stage_json) {
        StoryStage stage;
        stage.image = JsonString(json, "image");
        stage.audio = JsonString(json, "audio");
        stage.ok = read_transition(json, "okTransition");
        stage.home = read_transition(json, "homeTransition");
        const cJSON* controls = cJSON_GetObjectItemCaseSensitive(json, "controlSettings");
        stage.wheel = JsonBool(controls, "wheel");
        stage.ok_enabled = JsonBool(controls, "ok");
        stage.home_enabled = JsonBool(controls, "home");
        stage.pause = JsonBool(controls, "pause");
        stage.autoplay = JsonBool(controls, "autoplay");
        pack->stages.push_back(std::move(stage));
    }

    // Remember the title for the list, so it does not need to parse every pack.
    const std::string title_path = pack->folder_path + "/" + kTitleCacheName;
    if (!pack->title.empty() && !FileExists(title_path)) {
        WriteSmallText(title_path, pack->title);
    }
    ESP_LOGI(kTag, "Loaded \"%s\": %u stages, %u menus", pack->title.c_str(),
             static_cast<unsigned>(pack->stages.size()), static_cast<unsigned>(pack->actions.size()));
    return ESP_OK;
}

std::string AssetPath(const StoryPack& pack, const std::string& asset)
{
    return pack.folder_path + "/assets/" + asset;
}

}  // namespace story_service
