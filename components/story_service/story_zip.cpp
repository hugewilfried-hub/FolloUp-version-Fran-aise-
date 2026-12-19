#include "story_zip.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "miniz.h"

namespace story_service {
namespace {

constexpr const char* kTag = "StoryZip";
constexpr uint32_t kEndOfCentralDirSignature = 0x06054b50;
constexpr uint32_t kCentralFileSignature = 0x02014b50;
constexpr uint32_t kLocalFileSignature = 0x04034b50;
constexpr size_t kInputChunk = 16 * 1024;

struct PsramDeleter {
    void operator()(void* pointer) const { heap_caps_free(pointer); }
};
template <typename T>
using PsramPtr = std::unique_ptr<T, PsramDeleter>;

template <typename T>
PsramPtr<T> AllocatePsram(size_t size)
{
    return PsramPtr<T>(static_cast<T*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
}

uint16_t ReadU16(const uint8_t* bytes)
{
    return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
}

uint32_t ReadU32(const uint8_t* bytes)
{
    return static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
           (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
}

bool ReadAt(FILE* file, long offset, void* buffer, size_t size)
{
    return std::fseek(file, offset, SEEK_SET) == 0 && std::fread(buffer, 1, size, file) == size;
}

struct ZipEntry {
    std::string name;
    uint16_t method = 0;
    uint32_t compressed_size = 0;
    uint32_t size = 0;
    uint32_t local_header_offset = 0;
};

esp_err_t ReadCentralDirectory(FILE* file, std::vector<ZipEntry>* entries)
{
    if (std::fseek(file, 0, SEEK_END) != 0) {
        return ESP_FAIL;
    }
    const long file_size = std::ftell(file);
    if (file_size < 22) {
        return ESP_ERR_INVALID_SIZE;
    }
    const long tail_size = std::min<long>(file_size, 22 + 65535);
    PsramPtr<uint8_t> tail = AllocatePsram<uint8_t>(static_cast<size_t>(tail_size));
    if (!tail || !ReadAt(file, file_size - tail_size, tail.get(), static_cast<size_t>(tail_size))) {
        return ESP_ERR_NO_MEM;
    }
    long eocd = -1;
    for (long i = tail_size - 22; i >= 0; --i) {
        if (ReadU32(tail.get() + i) == kEndOfCentralDirSignature) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) {
        ESP_LOGW(kTag, "Not a ZIP archive");
        return ESP_ERR_INVALID_RESPONSE;
    }
    const uint16_t entry_count = ReadU16(tail.get() + eocd + 10);
    const uint32_t directory_size = ReadU32(tail.get() + eocd + 12);
    const uint32_t directory_offset = ReadU32(tail.get() + eocd + 16);
    tail.reset();

    PsramPtr<uint8_t> directory = AllocatePsram<uint8_t>(directory_size + 1);
    if (!directory || !ReadAt(file, directory_offset, directory.get(), directory_size)) {
        return ESP_ERR_NO_MEM;
    }
    const uint8_t* cursor = directory.get();
    const uint8_t* end = cursor + directory_size;
    entries->clear();
    for (uint16_t i = 0; i < entry_count && cursor + 46 <= end; ++i) {
        if (ReadU32(cursor) != kCentralFileSignature) {
            break;
        }
        ZipEntry entry = {};
        entry.method = ReadU16(cursor + 10);
        entry.compressed_size = ReadU32(cursor + 20);
        entry.size = ReadU32(cursor + 24);
        const uint16_t name_length = ReadU16(cursor + 28);
        const uint16_t extra_length = ReadU16(cursor + 30);
        const uint16_t comment_length = ReadU16(cursor + 32);
        entry.local_header_offset = ReadU32(cursor + 42);
        if (cursor + 46 + name_length > end) {
            break;
        }
        entry.name.assign(reinterpret_cast<const char*>(cursor + 46), name_length);
        entries->push_back(std::move(entry));
        cursor += 46 + name_length + extra_length + comment_length;
    }
    return entries->empty() ? ESP_ERR_NOT_FOUND : ESP_OK;
}

// Refuses absolute paths and "..", so an archive cannot write outside its folder.
bool IsSafeName(const std::string& name)
{
    if (name.empty() || name[0] == '/' || name[0] == '\\') {
        return false;
    }
    size_t start = 0;
    while (start <= name.size()) {
        size_t slash = name.find_first_of("/\\", start);
        if (slash == std::string::npos) {
            slash = name.size();
        }
        if (name.compare(start, slash - start, "..") == 0 && slash - start == 2) {
            return false;
        }
        start = slash + 1;
    }
    return true;
}

void MakeParentFolders(const std::string& folder, const std::string& name)
{
    size_t slash = name.find('/');
    while (slash != std::string::npos) {
        (void)mkdir((folder + "/" + name.substr(0, slash)).c_str(), 0775);
        slash = name.find('/', slash + 1);
    }
}

bool IsStoryJson(const std::string& name)
{
    if (name.size() != 10) {
        return false;
    }
    return std::equal(name.begin(), name.end(), "story.json", [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == b;
    });
}

esp_err_t ExtractEntry(FILE* zip, const ZipEntry& entry, const std::string& out_path)
{
    uint8_t local[30] = {};
    if (!ReadAt(zip, entry.local_header_offset, local, sizeof(local)) ||
        ReadU32(local) != kLocalFileSignature) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    const long data_offset = static_cast<long>(entry.local_header_offset) + 30 +
                             ReadU16(local + 26) + ReadU16(local + 28);
    if (std::fseek(zip, data_offset, SEEK_SET) != 0) {
        return ESP_FAIL;
    }
    if (entry.method != 0 && entry.method != 8) {
        ESP_LOGW(kTag, "Unsupported compression %u for %s", entry.method, entry.name.c_str());
        return ESP_ERR_NOT_SUPPORTED;
    }

    FILE* out = std::fopen(out_path.c_str(), "wb");
    if (out == nullptr) {
        ESP_LOGW(kTag, "Cannot create %s", out_path.c_str());
        return ESP_FAIL;
    }
    PsramPtr<uint8_t> input = AllocatePsram<uint8_t>(kInputChunk);
    if (!input) {
        std::fclose(out);
        return ESP_ERR_NO_MEM;
    }

    esp_err_t result = ESP_OK;
    uint32_t remaining = entry.compressed_size;
    if (entry.method == 0) {
        while (remaining > 0) {
            const size_t chunk = std::min<size_t>(remaining, kInputChunk);
            if (std::fread(input.get(), 1, chunk, zip) != chunk ||
                std::fwrite(input.get(), 1, chunk, out) != chunk) {
                result = ESP_FAIL;
                break;
            }
            remaining -= chunk;
        }
    } else {
        PsramPtr<tinfl_decompressor> inflater =
            AllocatePsram<tinfl_decompressor>(sizeof(tinfl_decompressor));
        PsramPtr<uint8_t> dictionary = AllocatePsram<uint8_t>(TINFL_LZ_DICT_SIZE);
        if (!inflater || !dictionary) {
            std::fclose(out);
            return ESP_ERR_NO_MEM;
        }
        tinfl_init(inflater.get());
        size_t dict_offset = 0;
        size_t available = 0;
        const uint8_t* next_in = input.get();
        uint32_t written = 0;
        for (;;) {
            if (available == 0 && remaining > 0) {
                const size_t chunk = std::min<size_t>(remaining, kInputChunk);
                if (std::fread(input.get(), 1, chunk, zip) != chunk) {
                    result = ESP_FAIL;
                    break;
                }
                remaining -= chunk;
                available = chunk;
                next_in = input.get();
            }
            size_t in_size = available;
            size_t out_size = TINFL_LZ_DICT_SIZE - dict_offset;
            const tinfl_status status = tinfl_decompress(
                inflater.get(), next_in, &in_size, dictionary.get(),
                dictionary.get() + dict_offset, &out_size,
                remaining > 0 ? TINFL_FLAG_HAS_MORE_INPUT : 0);
            next_in += in_size;
            available -= in_size;
            if (out_size > 0) {
                if (std::fwrite(dictionary.get() + dict_offset, 1, out_size, out) != out_size) {
                    result = ESP_FAIL;
                    break;
                }
                written += out_size;
                dict_offset = (dict_offset + out_size) & (TINFL_LZ_DICT_SIZE - 1);
            }
            if (status == TINFL_STATUS_DONE) {
                break;
            }
            if (status < TINFL_STATUS_DONE ||
                (status == TINFL_STATUS_NEEDS_MORE_INPUT && remaining == 0 && available == 0)) {
                ESP_LOGW(kTag, "Inflate failed for %s (status %d)", entry.name.c_str(),
                         static_cast<int>(status));
                result = ESP_FAIL;
                break;
            }
        }
        if (result == ESP_OK && written != entry.size) {
            ESP_LOGW(kTag, "Size mismatch for %s", entry.name.c_str());
            result = ESP_FAIL;
        }
    }
    if (std::fclose(out) != 0) {
        result = ESP_FAIL;
    }
    if (result != ESP_OK) {
        std::remove(out_path.c_str());
    }
    return result;
}

}  // namespace

esp_err_t ExtractZip(const std::string& zip_path, const std::string& folder,
                     const std::function<void(int)>& progress)
{
    FILE* zip = std::fopen(zip_path.c_str(), "rb");
    if (zip == nullptr) {
        return ESP_ERR_NOT_FOUND;
    }
    std::vector<ZipEntry> entries;
    esp_err_t err = ReadCentralDirectory(zip, &entries);
    if (err != ESP_OK) {
        std::fclose(zip);
        return err;
    }

    // Some packs wrap everything in one top-level folder: strip it so story.json lands at
    // the root of `folder`.
    std::string prefix;
    for (const ZipEntry& entry : entries) {
        const size_t slash = entry.name.rfind('/');
        const std::string base = slash == std::string::npos ? entry.name : entry.name.substr(slash + 1);
        if (IsStoryJson(base)) {
            prefix = slash == std::string::npos ? "" : entry.name.substr(0, slash + 1);
            break;
        }
    }

    (void)mkdir(folder.c_str(), 0775);
    const ZipEntry* story_json = nullptr;
    uint64_t total = 0;
    for (const ZipEntry& entry : entries) {
        total += entry.size;
    }
    uint64_t done = 0;
    int last_percent = -1;
    for (const ZipEntry& entry : entries) {
        if (entry.name.empty() || entry.name.back() == '/' ||
            entry.name.compare(0, prefix.size(), prefix) != 0) {
            continue;
        }
        const std::string name = entry.name.substr(prefix.size());
        if (!IsSafeName(name) || name.rfind("__MACOSX", 0) == 0) {
            continue;
        }
        if (IsStoryJson(name)) {
            story_json = &entry;
            continue;
        }
        MakeParentFolders(folder, name);
        err = ExtractEntry(zip, entry, folder + "/" + name);
        if (err != ESP_OK) {
            std::fclose(zip);
            return err;
        }
        done += entry.size;
        const int percent = total == 0 ? 100 : static_cast<int>((done * 100) / total);
        if (progress && percent != last_percent) {
            last_percent = percent;
            progress(percent);
        }
        vTaskDelay(1);
    }
    if (story_json == nullptr) {
        std::fclose(zip);
        ESP_LOGW(kTag, "No story.json in %s", zip_path.c_str());
        return ESP_ERR_NOT_FOUND;
    }
    err = ExtractEntry(zip, *story_json, folder + "/story.json");
    std::fclose(zip);
    if (err == ESP_OK && progress) {
        progress(100);
    }
    return err;
}

}  // namespace story_service
