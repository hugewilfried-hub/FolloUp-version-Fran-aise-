#include "epub_reader.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "html_text.h"
#include "miniz.h"

namespace book_service {
namespace {

constexpr const char* kTag = "Epub";
constexpr uint32_t kEndOfCentralDirSignature = 0x06054b50;
constexpr uint32_t kCentralFileSignature = 0x02014b50;
constexpr uint32_t kLocalFileSignature = 0x04034b50;
constexpr size_t kMaxEntrySize = 8 * 1024 * 1024;

struct PsramDeleter {
    void operator()(void* pointer) const { heap_caps_free(pointer); }
};
using PsramBuffer = std::unique_ptr<char, PsramDeleter>;

PsramBuffer AllocatePsram(size_t size)
{
    return PsramBuffer(
        static_cast<char*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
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

struct ZipEntry {
    std::string name;
    uint16_t method = 0;
    uint32_t compressed_size = 0;
    uint32_t size = 0;
    uint32_t local_header_offset = 0;
};

bool ReadAt(FILE* file, long offset, void* buffer, size_t size)
{
    return std::fseek(file, offset, SEEK_SET) == 0 && std::fread(buffer, 1, size, file) == size;
}

esp_err_t ReadCentralDirectory(FILE* file, std::vector<ZipEntry>* entries)
{
    if (std::fseek(file, 0, SEEK_END) != 0) {
        return ESP_FAIL;
    }
    const long file_size = std::ftell(file);
    if (file_size < 22) {
        return ESP_ERR_INVALID_SIZE;
    }

    // The end-of-central-directory record sits in the last 22 bytes plus an optional
    // comment of up to 64 KB.
    const long tail_size = std::min<long>(file_size, 22 + 65535);
    PsramBuffer tail = AllocatePsram(static_cast<size_t>(tail_size));
    if (!tail || !ReadAt(file, file_size - tail_size, tail.get(), static_cast<size_t>(tail_size))) {
        return ESP_ERR_NO_MEM;
    }
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(tail.get());
    long eocd = -1;
    for (long i = tail_size - 22; i >= 0; --i) {
        if (ReadU32(bytes + i) == kEndOfCentralDirSignature) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) {
        ESP_LOGW(kTag, "Not a ZIP archive (no end of central directory)");
        return ESP_ERR_INVALID_RESPONSE;
    }
    const uint16_t entry_count = ReadU16(bytes + eocd + 10);
    const uint32_t directory_size = ReadU32(bytes + eocd + 12);
    const uint32_t directory_offset = ReadU32(bytes + eocd + 16);
    tail.reset();

    PsramBuffer directory = AllocatePsram(directory_size + 1);
    if (!directory || !ReadAt(file, directory_offset, directory.get(), directory_size)) {
        return ESP_ERR_NO_MEM;
    }
    const uint8_t* cursor = reinterpret_cast<const uint8_t*>(directory.get());
    const uint8_t* end = cursor + directory_size;
    entries->clear();
    entries->reserve(entry_count);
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

// Extracts an entry into a NUL-terminated PSRAM buffer.
esp_err_t Extract(FILE* file, const ZipEntry& entry, PsramBuffer* out, size_t* out_size)
{
    if (entry.size > kMaxEntrySize || entry.compressed_size > kMaxEntrySize) {
        return ESP_ERR_INVALID_SIZE;
    }
    uint8_t local[30] = {};
    if (!ReadAt(file, entry.local_header_offset, local, sizeof(local)) ||
        ReadU32(local) != kLocalFileSignature) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    const long data_offset = static_cast<long>(entry.local_header_offset) + 30 +
                             ReadU16(local + 26) + ReadU16(local + 28);

    PsramBuffer output = AllocatePsram(entry.size + 1);
    if (!output) {
        return ESP_ERR_NO_MEM;
    }
    if (entry.method == 0) {
        if (!ReadAt(file, data_offset, output.get(), entry.size)) {
            return ESP_FAIL;
        }
    } else if (entry.method == 8) {
        PsramBuffer compressed = AllocatePsram(entry.compressed_size + 1);
        if (!compressed) {
            return ESP_ERR_NO_MEM;
        }
        if (!ReadAt(file, data_offset, compressed.get(), entry.compressed_size)) {
            return ESP_FAIL;
        }
        std::unique_ptr<tinfl_decompressor, PsramDeleter> inflater(
            static_cast<tinfl_decompressor*>(heap_caps_malloc(
                sizeof(tinfl_decompressor), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
        if (!inflater) {
            return ESP_ERR_NO_MEM;
        }
        tinfl_init(inflater.get());
        size_t in_size = entry.compressed_size;
        size_t produced = entry.size;
        const tinfl_status status = tinfl_decompress(
            inflater.get(),
            reinterpret_cast<const mz_uint8*>(compressed.get()),
            &in_size,
            reinterpret_cast<mz_uint8*>(output.get()),
            reinterpret_cast<mz_uint8*>(output.get()),
            &produced,
            TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        if (status != TINFL_STATUS_DONE || produced != entry.size) {
            ESP_LOGW(kTag, "Inflate failed for %s (status %d)", entry.name.c_str(),
                     static_cast<int>(status));
            return ESP_FAIL;
        }
    } else {
        ESP_LOGW(kTag, "Unsupported compression %u for %s", entry.method, entry.name.c_str());
        return ESP_ERR_NOT_SUPPORTED;
    }
    output.get()[entry.size] = '\0';
    *out_size = entry.size;
    *out = std::move(output);
    return ESP_OK;
}

const ZipEntry* FindEntry(const std::vector<ZipEntry>& entries, std::string_view name)
{
    for (const ZipEntry& entry : entries) {
        if (entry.name == name) {
            return &entry;
        }
    }
    // Some books disagree with their own manifest on letter case.
    for (const ZipEntry& entry : entries) {
        if (entry.name.size() == name.size() &&
            std::equal(entry.name.begin(), entry.name.end(), name.begin(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) ==
                       std::tolower(static_cast<unsigned char>(b));
            })) {
            return &entry;
        }
    }
    return nullptr;
}

// Value of attribute `name` inside the tag text `tag` ("<item id=... href=...>").
std::string Attribute(std::string_view tag, std::string_view name)
{
    size_t pos = 0;
    while ((pos = tag.find(name, pos)) != std::string_view::npos) {
        const bool starts_word = pos > 0 && (tag[pos - 1] == ' ' || tag[pos - 1] == '\n' ||
                                             tag[pos - 1] == '\t' || tag[pos - 1] == '\r');
        size_t eq = pos + name.size();
        while (eq < tag.size() && tag[eq] == ' ') {
            ++eq;
        }
        if (!starts_word || eq >= tag.size() || tag[eq] != '=') {
            pos += name.size();
            continue;
        }
        size_t quote = eq + 1;
        while (quote < tag.size() && tag[quote] == ' ') {
            ++quote;
        }
        if (quote >= tag.size() || (tag[quote] != '"' && tag[quote] != '\'')) {
            return {};
        }
        const size_t close = tag.find(tag[quote], quote + 1);
        if (close == std::string_view::npos) {
            return {};
        }
        return std::string(tag.substr(quote + 1, close - quote - 1));
    }
    return {};
}

// Calls `visit` with the text of every element tag whose local name is `element`
// ("item", "itemref", "rootfile"), with or without a namespace prefix.
template <typename Visit>
void ForEachTag(std::string_view xml, std::string_view element, Visit visit)
{
    size_t pos = 0;
    while ((pos = xml.find('<', pos)) != std::string_view::npos) {
        const size_t end = xml.find('>', pos);
        if (end == std::string_view::npos) {
            return;
        }
        std::string_view tag = xml.substr(pos, end - pos + 1);
        size_t name_start = 1;
        size_t name_end = name_start;
        while (name_end < tag.size() && tag[name_end] != ' ' && tag[name_end] != '>' &&
               tag[name_end] != '/' && tag[name_end] != '\n' && tag[name_end] != '\t' &&
               tag[name_end] != '\r') {
            ++name_end;
        }
        std::string_view name = tag.substr(name_start, name_end - name_start);
        const size_t colon = name.find(':');
        if (colon != std::string_view::npos) {
            name = name.substr(colon + 1);
        }
        if (name == element) {
            visit(tag);
        }
        pos = end + 1;
    }
}

std::string DecodeUrl(const std::string& href)
{
    std::string decoded;
    decoded.reserve(href.size());
    for (size_t i = 0; i < href.size(); ++i) {
        if (href[i] == '%' && i + 2 < href.size()) {
            const std::string hex = href.substr(i + 1, 2);
            char* end = nullptr;
            const long value = std::strtol(hex.c_str(), &end, 16);
            if (end != nullptr && *end == '\0') {
                decoded.push_back(static_cast<char>(value));
                i += 2;
                continue;
            }
        }
        if (href[i] == '#') {
            break;  // fragment
        }
        decoded.push_back(href[i]);
    }
    return decoded;
}

// Joins the OPF folder and a relative href, resolving "./" and "../".
std::string ResolvePath(const std::string& base_folder, const std::string& href)
{
    std::vector<std::string> parts;
    auto push_segments = [&parts](const std::string& path) {
        size_t start = 0;
        while (start <= path.size()) {
            size_t slash = path.find('/', start);
            if (slash == std::string::npos) {
                slash = path.size();
            }
            const std::string segment = path.substr(start, slash - start);
            if (segment == "..") {
                if (!parts.empty()) {
                    parts.pop_back();
                }
            } else if (!segment.empty() && segment != ".") {
                parts.push_back(segment);
            }
            start = slash + 1;
        }
    };
    push_segments(base_folder);
    push_segments(href);
    std::string path;
    for (const std::string& part : parts) {
        if (!path.empty()) {
            path.push_back('/');
        }
        path += part;
    }
    return path;
}

}  // namespace

// Plain text of a TOC label: tags removed, common entities decoded, spaces collapsed.
std::string CleanLabel(std::string_view raw)
{
    std::string out;
    bool in_tag = false;
    bool space = false;
    for (size_t i = 0; i < raw.size(); ++i) {
        const char c = raw[i];
        if (in_tag) {
            in_tag = c != '>';
            continue;
        }
        if (c == '<') {
            in_tag = true;
            continue;
        }
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            space = !out.empty();
            continue;
        }
        if (space) {
            out.push_back(' ');
            space = false;
        }
        if (c == '&') {
            const size_t semi = raw.find(';', i);
            if (semi != std::string_view::npos && semi - i <= 10) {
                const std::string_view entity = raw.substr(i + 1, semi - i - 1);
                uint32_t code = 0;
                if (entity == "amp") {
                    code = '&';
                } else if (entity == "lt") {
                    code = '<';
                } else if (entity == "gt") {
                    code = '>';
                } else if (entity == "quot") {
                    code = '"';
                } else if (entity == "apos") {
                    code = '\'';
                } else if (entity == "nbsp") {
                    code = ' ';
                } else if (!entity.empty() && entity[0] == '#') {
                    const bool hex = entity.size() > 1 && (entity[1] == 'x' || entity[1] == 'X');
                    code = static_cast<uint32_t>(std::strtoul(
                        std::string(entity.substr(hex ? 2 : 1)).c_str(), nullptr, hex ? 16 : 10));
                }
                if (code != 0) {
                    if (code < 0x80) {
                        out.push_back(static_cast<char>(code));
                    } else if (code < 0x800) {
                        out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                    } else if (code < 0x10000) {
                        out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                    }
                    i = semi;
                    continue;
                }
            }
        }
        out.push_back(c);
    }
    return out;
}

std::string WithoutFragment(const std::string& href)
{
    const size_t hash = href.find('#');
    return hash == std::string::npos ? href : href.substr(0, hash);
}

struct TocEntry {
    std::string path;  // resolved, without fragment
    std::string title;
};

// EPUB 3 navigation document: the links of its <nav epub:type="toc">.
void ParseNavToc(std::string_view nav, const std::string& folder, std::vector<TocEntry>* toc)
{
    size_t start = nav.find("epub:type=\"toc\"");
    if (start == std::string_view::npos) {
        start = nav.find("<nav");
    }
    if (start == std::string_view::npos) {
        return;
    }
    size_t end = nav.find("</nav", start);
    if (end == std::string_view::npos) {
        end = nav.size();
    }
    const std::string_view block = nav.substr(start, end - start);
    size_t pos = 0;
    while ((pos = block.find("<a", pos)) != std::string_view::npos) {
        const size_t tag_end = block.find('>', pos);
        const size_t close = tag_end == std::string_view::npos ? std::string_view::npos
                                                               : block.find("</a>", tag_end);
        if (close == std::string_view::npos) {
            break;
        }
        const std::string href = Attribute(block.substr(pos, tag_end - pos + 1), "href");
        const std::string title = CleanLabel(block.substr(tag_end + 1, close - tag_end - 1));
        if (!href.empty() && !title.empty()) {
            toc->push_back({ResolvePath(folder, DecodeUrl(WithoutFragment(href))), title});
        }
        pos = close + 4;
    }
}

// EPUB 2 NCX: each navPoint's <text> label followed by its <content src>.
void ParseNcxToc(std::string_view ncx, const std::string& folder, std::vector<TocEntry>* toc)
{
    size_t pos = 0;
    while ((pos = ncx.find("<navLabel", pos)) != std::string_view::npos) {
        const size_t text_start = ncx.find("<text", pos);
        const size_t text_open_end =
            text_start == std::string_view::npos ? std::string_view::npos : ncx.find('>', text_start);
        const size_t text_end = text_open_end == std::string_view::npos
                                    ? std::string_view::npos
                                    : ncx.find("</text", text_open_end);
        const size_t content = text_end == std::string_view::npos ? std::string_view::npos
                                                                  : ncx.find("<content", text_end);
        if (content == std::string_view::npos) {
            break;
        }
        const size_t content_end = ncx.find('>', content);
        if (content_end == std::string_view::npos) {
            break;
        }
        const std::string src = Attribute(ncx.substr(content, content_end - content + 1), "src");
        const std::string title =
            CleanLabel(ncx.substr(text_open_end + 1, text_end - text_open_end - 1));
        if (!src.empty() && !title.empty()) {
            toc->push_back({ResolvePath(folder, DecodeUrl(WithoutFragment(src))), title});
        }
        pos = content_end + 1;
    }
}

bool SamePath(const std::string& a, const std::string& b)
{
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) ==
                      std::tolower(static_cast<unsigned char>(y));
           });
}

esp_err_t AppendEpubText(FILE* file, BookTextBuilder* builder, std::vector<BookChapter>* chapters)
{
    std::vector<ZipEntry> entries;
    esp_err_t err = ReadCentralDirectory(file, &entries);
    if (err != ESP_OK) {
        return err;
    }

    // META-INF/container.xml -> path of the OPF package document.
    const ZipEntry* container = FindEntry(entries, "META-INF/container.xml");
    if (container == nullptr) {
        ESP_LOGW(kTag, "No META-INF/container.xml");
        return ESP_ERR_NOT_FOUND;
    }
    PsramBuffer buffer;
    size_t size = 0;
    if ((err = Extract(file, *container, &buffer, &size)) != ESP_OK) {
        return err;
    }
    std::string opf_path;
    ForEachTag(std::string_view(buffer.get(), size), "rootfile", [&opf_path](std::string_view tag) {
        if (opf_path.empty()) {
            opf_path = Attribute(tag, "full-path");
        }
    });
    const ZipEntry* opf = opf_path.empty() ? nullptr : FindEntry(entries, opf_path);
    if (opf == nullptr) {
        ESP_LOGW(kTag, "OPF not found (%s)", opf_path.c_str());
        return ESP_ERR_NOT_FOUND;
    }
    if ((err = Extract(file, *opf, &buffer, &size)) != ESP_OK) {
        return err;
    }
    const std::string_view package(buffer.get(), size);
    const size_t slash = opf_path.rfind('/');
    const std::string opf_folder = slash == std::string::npos ? "" : opf_path.substr(0, slash);

    struct ManifestItem {
        std::string id;
        std::string href;
        std::string media_type;
        std::string properties;
    };
    std::vector<ManifestItem> manifest;
    ForEachTag(package, "item", [&manifest](std::string_view tag) {
        manifest.push_back({Attribute(tag, "id"), Attribute(tag, "href"),
                            Attribute(tag, "media-type"), Attribute(tag, "properties")});
    });
    // Table of contents: the EPUB 3 nav document, else the EPUB 2 NCX.
    std::string nav_path;
    std::string ncx_path;
    for (const ManifestItem& item : manifest) {
        if (nav_path.empty() && item.properties.find("nav") != std::string::npos) {
            nav_path = ResolvePath(opf_folder, DecodeUrl(item.href));
        }
        if (ncx_path.empty() && item.media_type == "application/x-dtbncx+xml") {
            ncx_path = ResolvePath(opf_folder, DecodeUrl(item.href));
        }
    }
    std::vector<std::string> spine_paths;
    ForEachTag(package, "itemref", [&](std::string_view tag) {
        const std::string idref = Attribute(tag, "idref");
        for (const ManifestItem& item : manifest) {
            if (item.id == idref && !item.href.empty()) {
                spine_paths.push_back(ResolvePath(opf_folder, DecodeUrl(item.href)));
                break;
            }
        }
    });
    buffer.reset();

    std::vector<TocEntry> toc;
    for (const bool nav : {true, false}) {
        const std::string& toc_path = nav ? nav_path : ncx_path;
        const ZipEntry* toc_entry = toc_path.empty() ? nullptr : FindEntry(entries, toc_path);
        if (!toc.empty() || toc_entry == nullptr || Extract(file, *toc_entry, &buffer, &size) != ESP_OK) {
            continue;
        }
        const size_t toc_slash = toc_path.rfind('/');
        const std::string toc_folder = toc_slash == std::string::npos ? "" : toc_path.substr(0, toc_slash);
        if (nav) {
            ParseNavToc(std::string_view(buffer.get(), size), toc_folder, &toc);
        } else {
            ParseNcxToc(std::string_view(buffer.get(), size), toc_folder, &toc);
        }
        buffer.reset();
    }

    if (spine_paths.empty()) {
        ESP_LOGW(kTag, "Empty spine");
        return ESP_ERR_NOT_FOUND;
    }
    if (FindEntry(entries, "META-INF/encryption.xml") != nullptr) {
        // Often only font obfuscation; real DRM shows up below as chapters failing to inflate.
        ESP_LOGW(kTag, "Book has META-INF/encryption.xml: may be DRM-protected");
    }

    int read_chapters = 0;
    for (const std::string& path : spine_paths) {
        const ZipEntry* chapter = FindEntry(entries, path);
        if (chapter == nullptr) {
            ESP_LOGW(kTag, "Missing chapter %s", path.c_str());
            continue;
        }
        if (Extract(file, *chapter, &buffer, &size) != ESP_OK) {
            continue;
        }
        const uint32_t before = static_cast<uint32_t>(builder->size());
        AppendHtmlText(buffer.get(), size, builder);
        buffer.reset();
        if (chapters != nullptr && builder->size() > before) {
            if (toc.empty()) {
                chapters->push_back({std::string(), before});  // title: its first line
            } else {
                for (const TocEntry& entry : toc) {
                    if (SamePath(entry.path, path)) {
                        chapters->push_back({entry.title, before});
                        break;
                    }
                }
            }
        }
        ++read_chapters;
        if (builder->truncated() || builder->failed()) {
            break;
        }
    }
    ESP_LOGI(kTag, "Read %d/%u chapters, %u bytes of text", read_chapters,
             static_cast<unsigned>(spine_paths.size()), static_cast<unsigned>(builder->size()));
    return read_chapters > 0 ? ESP_OK : ESP_ERR_NOT_FOUND;
}

}  // namespace book_service
