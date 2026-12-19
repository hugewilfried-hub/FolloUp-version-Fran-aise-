// Picture decoding for the story box: PNG (own decoder over the ROM inflater), JPEG (the
// ROM TJpgDec) and BMP, to an 8-bit gray image, then fitted to the screen box and
// Floyd-Steinberg dithered to black and white for the e-paper.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "miniz.h"
#include "rom/tjpgd.h"
#include "story_service.h"

namespace story_service {
namespace {

constexpr const char* kTag = "StoryPicture";
// STUdio pictures are 320x240; anything far bigger is refused rather than risking memory.
constexpr int kMaxSourcePixels = 1600 * 1200;
constexpr size_t kMaxFileBytes = 4 * 1024 * 1024;

struct PsramDeleter {
    void operator()(void* pointer) const { heap_caps_free(pointer); }
};
using PsramBytes = std::unique_ptr<uint8_t, PsramDeleter>;

PsramBytes AllocatePsram(size_t size)
{
    return PsramBytes(static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
}

struct GrayImage {
    int width = 0;
    int height = 0;
    PsramBytes pixels;  // width * height, 0 = black, 255 = white
};

bool AllocateGray(GrayImage* image, int width, int height)
{
    if (width <= 0 || height <= 0 || width * height > kMaxSourcePixels) {
        return false;
    }
    image->width = width;
    image->height = height;
    image->pixels = AllocatePsram(static_cast<size_t>(width) * height);
    return image->pixels != nullptr;
}

uint8_t Luma(int r, int g, int b)
{
    return static_cast<uint8_t>((r * 77 + g * 150 + b * 29) >> 8);
}

// Pixels with transparency are drawn over white.
uint8_t OverWhite(uint8_t gray, uint8_t alpha)
{
    return static_cast<uint8_t>((gray * alpha + 255 * (255 - alpha)) / 255);
}

uint32_t BigU32(const uint8_t* p)
{
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

uint16_t LittleU16(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t LittleU32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

// ---- PNG --------------------------------------------------------------------------------

uint8_t Paeth(int a, int b, int c)
{
    const int p = a + b - c;
    const int pa = std::abs(p - a);
    const int pb = std::abs(p - b);
    const int pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) {
        return static_cast<uint8_t>(a);
    }
    return static_cast<uint8_t>(pb <= pc ? b : c);
}

esp_err_t DecodePng(const uint8_t* data, size_t size, GrayImage* image)
{
    static const uint8_t kSignature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (size < 33 || std::memcmp(data, kSignature, 8) != 0) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    int width = 0;
    int height = 0;
    int depth = 0;
    int color_type = 0;
    int interlace = 0;
    uint8_t palette_gray[256] = {};
    uint8_t palette_alpha[256];
    std::memset(palette_alpha, 255, sizeof(palette_alpha));
    std::vector<uint8_t> idat;

    size_t pos = 8;
    while (pos + 12 <= size) {
        const uint32_t length = BigU32(data + pos);
        const uint8_t* type = data + pos + 4;
        const uint8_t* body = data + pos + 8;
        if (pos + 12 + length > size) {
            break;
        }
        if (std::memcmp(type, "IHDR", 4) == 0 && length >= 13) {
            width = static_cast<int>(BigU32(body));
            height = static_cast<int>(BigU32(body + 4));
            depth = body[8];
            color_type = body[9];
            interlace = body[12];
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            for (uint32_t i = 0; i < length / 3 && i < 256; ++i) {
                palette_gray[i] = Luma(body[i * 3], body[i * 3 + 1], body[i * 3 + 2]);
            }
        } else if (std::memcmp(type, "tRNS", 4) == 0 && color_type == 3) {
            for (uint32_t i = 0; i < length && i < 256; ++i) {
                palette_alpha[i] = body[i];
            }
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), body, body + length);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + length;
    }
    if (interlace != 0) {
        ESP_LOGW(kTag, "Interlaced PNG not supported");
        return ESP_ERR_NOT_SUPPORTED;
    }
    int channels = 0;
    switch (color_type) {
        case 0: channels = 1; break;
        case 2: channels = 3; break;
        case 3: channels = 1; break;
        case 4: channels = 2; break;
        case 6: channels = 4; break;
        default: return ESP_ERR_NOT_SUPPORTED;
    }
    if (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!AllocateGray(image, width, height) || idat.empty()) {
        return ESP_ERR_NO_MEM;
    }

    const size_t stride = (static_cast<size_t>(width) * channels * depth + 7) / 8;
    const size_t raw_size = (stride + 1) * static_cast<size_t>(height);
    PsramBytes raw = AllocatePsram(raw_size);
    if (!raw) {
        return ESP_ERR_NO_MEM;
    }
    // tinfl_decompress_mem_to_mem would put its ~11 KB decompressor on the task stack:
    // allocate it instead.
    std::unique_ptr<tinfl_decompressor, PsramDeleter> inflater(static_cast<tinfl_decompressor*>(
        heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    if (!inflater) {
        return ESP_ERR_NO_MEM;
    }
    tinfl_init(inflater.get());
    size_t in_size = idat.size();
    size_t inflated = raw_size;
    const tinfl_status status = tinfl_decompress(
        inflater.get(), idat.data(), &in_size, raw.get(), raw.get(), &inflated,
        TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    inflater.reset();
    idat.clear();
    idat.shrink_to_fit();
    if (status < TINFL_STATUS_DONE || inflated < raw_size) {
        ESP_LOGW(kTag, "PNG data could not be inflated");
        return ESP_FAIL;
    }

    // Undo the per-row filters in place.
    const size_t bpp = std::max<size_t>(1, (static_cast<size_t>(channels) * depth) / 8);
    std::vector<uint8_t> previous(stride, 0);
    for (int y = 0; y < height; ++y) {
        uint8_t* row = raw.get() + static_cast<size_t>(y) * (stride + 1);
        const uint8_t filter = row[0];
        uint8_t* line = row + 1;
        for (size_t i = 0; i < stride; ++i) {
            const int left = i >= bpp ? line[i - bpp] : 0;
            const int up = previous[i];
            const int up_left = i >= bpp ? previous[i - bpp] : 0;
            switch (filter) {
                case 1: line[i] = static_cast<uint8_t>(line[i] + left); break;
                case 2: line[i] = static_cast<uint8_t>(line[i] + up); break;
                case 3: line[i] = static_cast<uint8_t>(line[i] + ((left + up) >> 1)); break;
                case 4: line[i] = static_cast<uint8_t>(line[i] + Paeth(left, up, up_left)); break;
                default: break;
            }
        }
        std::memcpy(previous.data(), line, stride);

        uint8_t* out = image->pixels.get() + static_cast<size_t>(y) * width;
        for (int x = 0; x < width; ++x) {
            // Sample n of the row, scaled to 8 bits.
            auto sample = [&](int n) -> int {
                if (depth == 8) {
                    return line[static_cast<size_t>(x) * channels + n];
                }
                if (depth == 16) {
                    return line[(static_cast<size_t>(x) * channels + n) * 2];
                }
                const size_t bit = (static_cast<size_t>(x) * channels + n) * depth;
                const int value = (line[bit / 8] >> (8 - depth - (bit % 8))) & ((1 << depth) - 1);
                return color_type == 3 ? value : (value * 255) / ((1 << depth) - 1);
            };
            uint8_t gray = 255;
            switch (color_type) {
                case 0: gray = static_cast<uint8_t>(sample(0)); break;
                case 2: gray = Luma(sample(0), sample(1), sample(2)); break;
                case 3: {
                    const int index = sample(0);
                    gray = OverWhite(palette_gray[index], palette_alpha[index]);
                    break;
                }
                case 4: gray = OverWhite(static_cast<uint8_t>(sample(0)), static_cast<uint8_t>(sample(1))); break;
                case 6:
                    gray = OverWhite(Luma(sample(0), sample(1), sample(2)), static_cast<uint8_t>(sample(3)));
                    break;
                default: break;
            }
            out[x] = gray;
        }
    }
    return ESP_OK;
}

// ---- JPEG (ROM TJpgDec) -------------------------------------------------------------------

struct JpegSource {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
    GrayImage* image = nullptr;
};

UINT JpegInput(JDEC* decoder, BYTE* buffer, UINT count)
{
    JpegSource* source = static_cast<JpegSource*>(decoder->device);
    const size_t available = source->size - source->pos;
    const size_t n = std::min<size_t>(count, available);
    if (buffer != nullptr) {
        std::memcpy(buffer, source->data + source->pos, n);
    }
    source->pos += n;
    return static_cast<UINT>(n);
}

UINT JpegOutput(JDEC* decoder, void* bitmap, JRECT* rect)
{
    JpegSource* source = static_cast<JpegSource*>(decoder->device);
    const uint8_t* rgb = static_cast<const uint8_t*>(bitmap);
    GrayImage* image = source->image;
    for (int y = rect->top; y <= rect->bottom; ++y) {
        for (int x = rect->left; x <= rect->right; ++x) {
            if (x < image->width && y < image->height) {
                image->pixels.get()[static_cast<size_t>(y) * image->width + x] =
                    Luma(rgb[0], rgb[1], rgb[2]);
            }
            rgb += 3;
        }
    }
    return 1;
}

esp_err_t DecodeJpeg(const uint8_t* data, size_t size, GrayImage* image)
{
    constexpr size_t kWorkBytes = 4096;
    std::unique_ptr<uint8_t[]> work(new (std::nothrow) uint8_t[kWorkBytes]);
    if (!work) {
        return ESP_ERR_NO_MEM;
    }
    JpegSource source = {data, size, 0, image};
    JDEC decoder = {};
    JRESULT result = jd_prepare(&decoder, JpegInput, work.get(), kWorkBytes, &source);
    if (result != JDR_OK) {
        ESP_LOGW(kTag, "JPEG not supported (prepare %d, progressive JPEG?)", static_cast<int>(result));
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!AllocateGray(image, static_cast<int>(decoder.width), static_cast<int>(decoder.height))) {
        return ESP_ERR_NO_MEM;
    }
    std::memset(image->pixels.get(), 255, static_cast<size_t>(image->width) * image->height);
    result = jd_decomp(&decoder, JpegOutput, 0);
    if (result != JDR_OK) {
        ESP_LOGW(kTag, "JPEG decode failed (%d)", static_cast<int>(result));
        return ESP_FAIL;
    }
    return ESP_OK;
}

// ---- BMP ----------------------------------------------------------------------------------

esp_err_t DecodeBmp(const uint8_t* data, size_t size, GrayImage* image)
{
    if (size < 54 || data[0] != 'B' || data[1] != 'M') {
        return ESP_ERR_INVALID_RESPONSE;
    }
    const uint32_t pixel_offset = LittleU32(data + 10);
    const uint32_t header_size = LittleU32(data + 14);
    const int width = static_cast<int32_t>(LittleU32(data + 18));
    const int32_t raw_height = static_cast<int32_t>(LittleU32(data + 22));
    const int bits = LittleU16(data + 28);
    const uint32_t compression = LittleU32(data + 30);
    uint32_t colors = LittleU32(data + 46);
    const bool top_down = raw_height < 0;
    const int height = top_down ? -raw_height : raw_height;
    if (compression != 0 && compression != 3) {
        ESP_LOGW(kTag, "Compressed BMP not supported");
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (bits != 1 && bits != 4 && bits != 8 && bits != 24 && bits != 32) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    uint8_t palette[256];
    std::memset(palette, 255, sizeof(palette));
    if (bits <= 8) {
        if (colors == 0) {
            colors = 1U << bits;
        }
        const uint8_t* table = data + 14 + header_size;
        for (uint32_t i = 0; i < colors && i < 256 && table + i * 4 + 3 < data + size; ++i) {
            palette[i] = Luma(table[i * 4 + 2], table[i * 4 + 1], table[i * 4]);
        }
    }
    if (!AllocateGray(image, width, height)) {
        return ESP_ERR_NO_MEM;
    }
    const size_t stride = ((static_cast<size_t>(width) * bits + 31) / 32) * 4;
    if (pixel_offset + stride * height > size) {
        return ESP_ERR_INVALID_SIZE;
    }
    for (int y = 0; y < height; ++y) {
        const int source_row = top_down ? y : height - 1 - y;
        const uint8_t* row = data + pixel_offset + stride * source_row;
        uint8_t* out = image->pixels.get() + static_cast<size_t>(y) * width;
        for (int x = 0; x < width; ++x) {
            switch (bits) {
                case 24: out[x] = Luma(row[x * 3 + 2], row[x * 3 + 1], row[x * 3]); break;
                case 32: out[x] = Luma(row[x * 4 + 2], row[x * 4 + 1], row[x * 4]); break;
                case 8: out[x] = palette[row[x]]; break;
                case 4: out[x] = palette[(row[x / 2] >> (x % 2 == 0 ? 4 : 0)) & 0x0F]; break;
                case 1: out[x] = palette[(row[x / 8] >> (7 - x % 8)) & 1]; break;
                default: break;
            }
        }
    }
    return ESP_OK;
}

// ---- Fit and dither --------------------------------------------------------------------

void FitAndDither(const GrayImage& source, int max_width, int max_height, StoryBitmap* bitmap)
{
    const float scale = std::min(static_cast<float>(max_width) / source.width,
                                 static_cast<float>(max_height) / source.height);
    const int width = std::max(1, static_cast<int>(source.width * scale));
    const int height = std::max(1, static_cast<int>(source.height * scale));

    // Bilinear resample into a signed error-diffusion buffer.
    std::vector<int16_t> work(static_cast<size_t>(width) * height);
    for (int y = 0; y < height; ++y) {
        const float sy = std::max(0.0f, (y + 0.5f) / scale - 0.5f);
        const int y0 = std::min(static_cast<int>(sy), source.height - 1);
        const int y1 = std::min(y0 + 1, source.height - 1);
        const float fy = sy - y0;
        for (int x = 0; x < width; ++x) {
            const float sx = std::max(0.0f, (x + 0.5f) / scale - 0.5f);
            const int x0 = std::min(static_cast<int>(sx), source.width - 1);
            const int x1 = std::min(x0 + 1, source.width - 1);
            const float fx = sx - x0;
            const uint8_t* p = source.pixels.get();
            const float top = p[y0 * source.width + x0] * (1 - fx) + p[y0 * source.width + x1] * fx;
            const float bottom = p[y1 * source.width + x0] * (1 - fx) + p[y1 * source.width + x1] * fx;
            work[static_cast<size_t>(y) * width + x] =
                static_cast<int16_t>(top * (1 - fy) + bottom * fy);
        }
    }

    bitmap->width = width;
    bitmap->height = height;
    const int stride = (width + 7) / 8;
    bitmap->bits.assign(static_cast<size_t>(stride) * height, 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int16_t old_value = work[static_cast<size_t>(y) * width + x];
            const bool black = old_value < 128;
            const int error = old_value - (black ? 0 : 255);
            if (black) {
                bitmap->bits[static_cast<size_t>(y) * stride + x / 8] |=
                    static_cast<uint8_t>(0x80 >> (x % 8));
            }
            auto spread = [&](int dx, int dy, int weight) {
                const int nx = x + dx;
                const int ny = y + dy;
                if (nx >= 0 && nx < width && ny < height) {
                    int16_t& cell = work[static_cast<size_t>(ny) * width + nx];
                    cell = static_cast<int16_t>(std::clamp(cell + (error * weight) / 16, -512, 767));
                }
            };
            spread(1, 0, 7);
            spread(-1, 1, 3);
            spread(0, 1, 5);
            spread(1, 1, 1);
        }
    }
}

bool HasExtension(const std::string& path, const char* extension)
{
    const size_t length = std::strlen(extension);
    if (path.size() < length) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        if (std::tolower(static_cast<unsigned char>(path[path.size() - length + i])) != extension[i]) {
            return false;
        }
    }
    return true;
}

}  // namespace

esp_err_t LoadPicture(const std::string& path, int max_width, int max_height, StoryBitmap* bitmap)
{
    if (bitmap == nullptr || max_width <= 0 || max_height <= 0) {
        return ESP_ERR_INVALID_ARG;
    }
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        ESP_LOGW(kTag, "Cannot open %s", path.c_str());
        return ESP_ERR_NOT_FOUND;
    }
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (size <= 0 || static_cast<size_t>(size) > kMaxFileBytes) {
        std::fclose(file);
        return ESP_ERR_INVALID_SIZE;
    }
    PsramBytes data = AllocatePsram(static_cast<size_t>(size));
    if (!data) {
        std::fclose(file);
        return ESP_ERR_NO_MEM;
    }
    const size_t read = std::fread(data.get(), 1, static_cast<size_t>(size), file);
    std::fclose(file);
    if (read != static_cast<size_t>(size)) {
        return ESP_FAIL;
    }

    GrayImage image;
    esp_err_t err = ESP_ERR_NOT_SUPPORTED;
    const uint8_t* bytes = data.get();
    if (size > 8 && bytes[0] == 137 && bytes[1] == 'P') {
        err = DecodePng(bytes, static_cast<size_t>(size), &image);
    } else if (size > 3 && bytes[0] == 0xFF && bytes[1] == 0xD8) {
        err = DecodeJpeg(bytes, static_cast<size_t>(size), &image);
    } else if (size > 2 && bytes[0] == 'B' && bytes[1] == 'M') {
        err = DecodeBmp(bytes, static_cast<size_t>(size), &image);
    } else if (HasExtension(path, ".png") || HasExtension(path, ".jpg") || HasExtension(path, ".bmp")) {
        err = ESP_ERR_INVALID_RESPONSE;
    }
    data.reset();
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "Cannot decode %s: %s", path.c_str(), esp_err_to_name(err));
        return err;
    }
    FitAndDither(image, max_width, max_height, bitmap);
    return ESP_OK;
}

}  // namespace story_service
