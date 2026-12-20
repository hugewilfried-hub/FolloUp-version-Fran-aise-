#include "journal_service.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>

#include "esp_log.h"
#include "esp_random.h"
#include "mbedtls/aes.h"
#include "mbedtls/pkcs5.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "storage_service.h"

namespace journal_service {
namespace {

constexpr const char* kTag = "Journal";
constexpr const char* kNvsNamespace = "journal";
constexpr const char* kSaltKey = "salt";
constexpr const char* kCheckKey = "check";
constexpr const char* kWrappedKey = "wrapped";
constexpr const char* kAudioExt = ".son";
constexpr const char* kTextExt = ".txt";
constexpr char kMagic[4] = {'F', 'J', '0', '1'};
constexpr size_t kKeyBytes = 32;
constexpr size_t kSaltBytes = 16;
constexpr size_t kNonceBytes = 16;
constexpr unsigned kPbkdf2Iterations = 5000;
constexpr size_t kChunkBytes = 4096;
constexpr size_t kMaxTextBytes = 64 * 1024;

using Key = std::array<uint8_t, kKeyBytes>;

std::mutex s_mutex;
bool s_unlocked = false;
Key s_key = {};

// ---- Keys ---------------------------------------------------------------------------------

bool ReadBlob(nvs_handle_t handle, const char* name, uint8_t* out, size_t size)
{
    size_t length = size;
    return nvs_get_blob(handle, name, out, &length) == ESP_OK && length == size;
}

bool PinIsValid(const std::string& pin)
{
    return pin.size() == static_cast<size_t>(kPinLength) &&
           std::all_of(pin.begin(), pin.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// Key derived from the code; the check value and the wrapping pad both come from it.
bool DeriveFromPin(const std::string& pin, const uint8_t* salt, Key* check, Key* pad)
{
    Key derived = {};
    if (mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256,
                                      reinterpret_cast<const unsigned char*>(pin.data()),
                                      pin.size(), salt, kSaltBytes, kPbkdf2Iterations,
                                      derived.size(), derived.data()) != 0) {
        return false;
    }
    auto hash_with_label = [&derived](const char* label, Key* out) {
        uint8_t input[16 + kKeyBytes] = {};
        const size_t label_length = std::strlen(label);
        std::memcpy(input, label, label_length);
        std::memcpy(input + label_length, derived.data(), derived.size());
        mbedtls_sha256(input, label_length + derived.size(), out->data(), 0);
        mbedtls_platform_zeroize(input, sizeof(input));
    };
    hash_with_label("FJ-check", check);
    hash_with_label("FJ-wrap", pad);
    mbedtls_platform_zeroize(derived.data(), derived.size());
    return true;
}

bool CardReady()
{
    return storage_service::IsMounted() && !storage_service::IsUsbModeActive();
}

std::string FolderPath()
{
    return std::string(storage_service::MountPoint()) + "/" + kFolderName;
}

bool HasSuffix(const std::string& name, const char* suffix)
{
    const size_t length = std::strlen(suffix);
    return name.size() > length && name.compare(name.size() - length, length, suffix) == 0;
}

bool IdIsSafe(const std::string& id)
{
    return !id.empty() && id.size() < 40 &&
           std::all_of(id.begin(), id.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == '-';
           });
}

// ---- Encrypted files ------------------------------------------------------------------------

// Streams AES-256-CTR over a file: header (magic + nonce) then the ciphertext.
class CtrStream {
public:
    explicit CtrStream(const Key& key, const uint8_t* nonce)
    {
        mbedtls_aes_init(&aes_);
        mbedtls_aes_setkey_enc(&aes_, key.data(), kKeyBytes * 8);
        std::memcpy(counter_, nonce, kNonceBytes);
    }
    ~CtrStream()
    {
        mbedtls_aes_free(&aes_);
        mbedtls_platform_zeroize(stream_block_, sizeof(stream_block_));
    }

    void Apply(const uint8_t* in, uint8_t* out, size_t length)
    {
        mbedtls_aes_crypt_ctr(&aes_, length, &offset_, counter_, stream_block_, in, out);
    }

private:
    mbedtls_aes_context aes_ = {};
    size_t offset_ = 0;
    uint8_t counter_[kNonceBytes] = {};
    uint8_t stream_block_[16] = {};
};

class EncryptedWriter {
public:
    EncryptedWriter(const std::string& path, const Key& key) : path_(path), buffer_(kChunkBytes)
    {
        uint8_t nonce[kNonceBytes] = {};
        esp_fill_random(nonce, sizeof(nonce));
        file_ = std::fopen(path.c_str(), "wb");
        if (file_ != nullptr) {
            ok_ = std::fwrite(kMagic, 1, sizeof(kMagic), file_) == sizeof(kMagic) &&
                  std::fwrite(nonce, 1, sizeof(nonce), file_) == sizeof(nonce);
            stream_ = new CtrStream(key, nonce);
        }
    }
    ~EncryptedWriter()
    {
        delete stream_;
        if (file_ != nullptr) {
            std::fclose(file_);
        }
    }

    void Write(const void* data, size_t length)
    {
        const uint8_t* bytes = static_cast<const uint8_t*>(data);
        while (ok_ && length > 0) {
            const size_t piece = std::min(length, buffer_.size());
            stream_->Apply(bytes, buffer_.data(), piece);
            ok_ = std::fwrite(buffer_.data(), 1, piece, file_) == piece;
            bytes += piece;
            length -= piece;
        }
    }

    // Closes the file; removes it when anything failed.
    bool Finish()
    {
        if (file_ == nullptr) {
            return false;
        }
        ok_ = std::fclose(file_) == 0 && ok_;
        file_ = nullptr;
        mbedtls_platform_zeroize(buffer_.data(), buffer_.size());
        if (!ok_) {
            std::remove(path_.c_str());
        }
        return ok_;
    }

private:
    std::string path_;
    FILE* file_ = nullptr;
    CtrStream* stream_ = nullptr;
    bool ok_ = false;
    // On the heap: callers run on small input-task stacks.
    std::vector<uint8_t> buffer_;
};

// Opens an encrypted file; returns nullptr on a missing or foreign file.
FILE* OpenEncrypted(const std::string& path, uint8_t* nonce, long* payload_size)
{
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return nullptr;
    }
    char magic[sizeof(kMagic)] = {};
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    const long header = static_cast<long>(sizeof(kMagic) + kNonceBytes);
    if (size < header || std::fread(magic, 1, sizeof(magic), file) != sizeof(magic) ||
        std::memcmp(magic, kMagic, sizeof(kMagic)) != 0 ||
        std::fread(nonce, 1, kNonceBytes, file) != kNonceBytes) {
        std::fclose(file);
        return nullptr;
    }
    *payload_size = size - header;
    return file;
}

esp_err_t ReadText(const std::string& path, const Key& key, std::string* text)
{
    uint8_t nonce[kNonceBytes] = {};
    long size = 0;
    FILE* file = OpenEncrypted(path, nonce, &size);
    if (file == nullptr) {
        return ESP_ERR_NOT_FOUND;
    }
    if (size > static_cast<long>(kMaxTextBytes)) {
        size = static_cast<long>(kMaxTextBytes);
    }
    std::string data(static_cast<size_t>(size), '\0');
    const size_t read = std::fread(data.data(), 1, data.size(), file);
    std::fclose(file);
    data.resize(read);
    CtrStream stream(key, nonce);
    stream.Apply(reinterpret_cast<const uint8_t*>(data.data()),
                 reinterpret_cast<uint8_t*>(data.data()), data.size());
    *text = std::move(data);
    return ESP_OK;
}

bool CopyKeyIfUnlocked(Key* key)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (!s_unlocked) {
        return false;
    }
    *key = s_key;
    return true;
}

int64_t CreatedFromId(const std::string& id)
{
    const size_t dash = id.find('-');
    return std::strtoll(id.substr(0, dash).c_str(), nullptr, 16);
}

}  // namespace

State GetState()
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_unlocked) {
            return State::kUnlocked;
        }
    }
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return State::kNoPin;
    }
    uint8_t check[kKeyBytes] = {};
    const bool has_pin = ReadBlob(handle, kCheckKey, check, sizeof(check));
    nvs_close(handle);
    return has_pin ? State::kLocked : State::kNoPin;
}

esp_err_t SetupPin(const std::string& pin)
{
    if (!PinIsValid(pin)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (GetState() != State::kNoPin) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t salt[kSaltBytes] = {};
    esp_fill_random(salt, sizeof(salt));
    Key journal_key = {};
    esp_fill_random(journal_key.data(), journal_key.size());
    Key check = {};
    Key pad = {};
    if (!DeriveFromPin(pin, salt, &check, &pad)) {
        return ESP_FAIL;
    }
    Key wrapped = {};
    for (size_t i = 0; i < kKeyBytes; ++i) {
        wrapped[i] = journal_key[i] ^ pad[i];
    }
    mbedtls_platform_zeroize(pad.data(), pad.size());

    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_blob(handle, kSaltKey, salt, sizeof(salt));
        if (err == ESP_OK) {
            err = nvs_set_blob(handle, kWrappedKey, wrapped.data(), wrapped.size());
        }
        if (err == ESP_OK) {
            // Written last: its presence means the code is fully set up.
            err = nvs_set_blob(handle, kCheckKey, check.data(), check.size());
        }
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "Cannot store the journal code: %s", esp_err_to_name(err));
        mbedtls_platform_zeroize(journal_key.data(), journal_key.size());
        return err;
    }
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_key = journal_key;
        s_unlocked = true;
    }
    mbedtls_platform_zeroize(journal_key.data(), journal_key.size());
    ESP_LOGI(kTag, "Journal code set");
    return ESP_OK;
}

// Stores the wrapped journal key, its salt and the check value for `pin`.
static esp_err_t StoreKeyForPin(const std::string& pin, const Key& journal_key)
{
    uint8_t salt[kSaltBytes] = {};
    esp_fill_random(salt, sizeof(salt));
    Key check = {};
    Key pad = {};
    if (!DeriveFromPin(pin, salt, &check, &pad)) {
        return ESP_FAIL;
    }
    Key wrapped = {};
    for (size_t i = 0; i < kKeyBytes; ++i) {
        wrapped[i] = journal_key[i] ^ pad[i];
    }
    mbedtls_platform_zeroize(pad.data(), pad.size());

    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_blob(handle, kSaltKey, salt, sizeof(salt));
        if (err == ESP_OK) {
            err = nvs_set_blob(handle, kWrappedKey, wrapped.data(), wrapped.size());
        }
        if (err == ESP_OK) {
            err = nvs_set_blob(handle, kCheckKey, check.data(), check.size());
        }
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    return err;
}

esp_err_t ChangePin(const std::string& old_pin, const std::string& new_pin)
{
    if (!PinIsValid(new_pin)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!Unlock(old_pin)) {
        return ESP_ERR_INVALID_STATE;
    }
    Key journal_key = {};
    if (!CopyKeyIfUnlocked(&journal_key)) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t err = StoreKeyForPin(new_pin, journal_key);
    mbedtls_platform_zeroize(journal_key.data(), journal_key.size());
    ESP_LOGI(kTag, "Journal code change: %s", esp_err_to_name(err));
    return err;
}

bool Unlock(const std::string& pin)
{
    if (!PinIsValid(pin)) {
        return false;
    }
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    uint8_t salt[kSaltBytes] = {};
    Key stored_check = {};
    Key wrapped = {};
    const bool ok = ReadBlob(handle, kSaltKey, salt, sizeof(salt)) &&
                    ReadBlob(handle, kCheckKey, stored_check.data(), stored_check.size()) &&
                    ReadBlob(handle, kWrappedKey, wrapped.data(), wrapped.size());
    nvs_close(handle);
    if (!ok) {
        return false;
    }
    Key check = {};
    Key pad = {};
    if (!DeriveFromPin(pin, salt, &check, &pad)) {
        return false;
    }
    uint8_t diff = 0;
    for (size_t i = 0; i < kKeyBytes; ++i) {
        diff |= check[i] ^ stored_check[i];
    }
    if (diff != 0) {
        mbedtls_platform_zeroize(pad.data(), pad.size());
        ESP_LOGI(kTag, "Wrong journal code");
        return false;
    }
    std::lock_guard<std::mutex> lock(s_mutex);
    for (size_t i = 0; i < kKeyBytes; ++i) {
        s_key[i] = wrapped[i] ^ pad[i];
    }
    s_unlocked = true;
    mbedtls_platform_zeroize(pad.data(), pad.size());
    ESP_LOGI(kTag, "Journal unlocked");
    return true;
}

void Lock()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_unlocked) {
        ESP_LOGI(kTag, "Journal locked");
    }
    mbedtls_platform_zeroize(s_key.data(), s_key.size());
    s_unlocked = false;
}

esp_err_t EraseAll()
{
    Lock();
    if (CardReady()) {
        const std::string folder = FolderPath();
        if (DIR* dir = opendir(folder.c_str())) {
            std::vector<std::string> names;
            while (const dirent* item = readdir(dir)) {
                const std::string name = item->d_name;
                if (HasSuffix(name, kAudioExt) || HasSuffix(name, kTextExt)) {
                    names.push_back(name);
                }
            }
            closedir(dir);
            for (const std::string& name : names) {
                std::remove((folder + "/" + name).c_str());
            }
        }
    }
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &handle) == ESP_OK) {
        (void)nvs_erase_all(handle);
        (void)nvs_commit(handle);
        nvs_close(handle);
    }
    ESP_LOGI(kTag, "Journal erased");
    return ESP_OK;
}

esp_err_t List(std::vector<Entry>* entries)
{
    if (entries == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    entries->clear();
    Key key = {};
    if (!CopyKeyIfUnlocked(&key) || !CardReady()) {
        return ESP_ERR_INVALID_STATE;
    }
    const std::string folder = FolderPath();
    DIR* dir = opendir(folder.c_str());
    if (dir == nullptr) {
        mbedtls_platform_zeroize(key.data(), key.size());
        return mkdir(folder.c_str(), 0775) == 0 ? ESP_OK : ESP_FAIL;
    }
    std::vector<std::string> ids;
    std::vector<std::string> names;
    while (const dirent* item = readdir(dir)) {
        names.push_back(item->d_name);
    }
    closedir(dir);
    for (const std::string& name : names) {
        std::string id;
        if (HasSuffix(name, kAudioExt)) {
            id = name.substr(0, name.size() - std::strlen(kAudioExt));
        } else if (HasSuffix(name, kTextExt)) {
            id = name.substr(0, name.size() - std::strlen(kTextExt));
        }
        if (IdIsSafe(id) && std::find(ids.begin(), ids.end(), id) == ids.end()) {
            ids.push_back(id);
        }
    }
    for (const std::string& id : ids) {
        Entry entry;
        entry.id = id;
        entry.created_unix_seconds = CreatedFromId(id);
        entry.has_audio = std::find(names.begin(), names.end(), id + kAudioExt) != names.end();
        (void)ReadText(folder + "/" + id + kTextExt, key, &entry.text);
        entries->push_back(std::move(entry));
    }
    mbedtls_platform_zeroize(key.data(), key.size());
    std::sort(entries->begin(), entries->end(), [](const Entry& a, const Entry& b) {
        return a.created_unix_seconds > b.created_unix_seconds ||
               (a.created_unix_seconds == b.created_unix_seconds && a.id > b.id);
    });
    return ESP_OK;
}

esp_err_t SaveClip(const recording_service::RecordedClip& clip, std::string* id)
{
    if (id == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    Key key = {};
    if (!CopyKeyIfUnlocked(&key) || !CardReady()) {
        return ESP_ERR_INVALID_STATE;
    }
    const std::string folder = FolderPath();
    (void)mkdir(folder.c_str(), 0775);
    char name[32] = {};
    std::snprintf(name, sizeof(name), "%08llx-%04x",
                  static_cast<unsigned long long>(std::time(nullptr)),
                  static_cast<unsigned>(esp_random() & 0xFFFF));
    *id = name;
    EncryptedWriter writer(folder + "/" + *id + kAudioExt, key);
    mbedtls_platform_zeroize(key.data(), key.size());
    const uint32_t rate = clip.sample_rate_hz();
    writer.Write(&rate, sizeof(rate));
    clip.ForEachChunk([&writer](const int16_t* samples, size_t count) {
        writer.Write(samples, count * sizeof(int16_t));
    });
    if (!writer.Finish()) {
        ESP_LOGW(kTag, "Cannot save a journal take");
        return ESP_FAIL;
    }
    ESP_LOGI(kTag, "Journal take saved (%u ms)", static_cast<unsigned>(clip.duration_ms()));
    return ESP_OK;
}

esp_err_t SaveText(const std::string& id, const std::string& text)
{
    if (!IdIsSafe(id)) {
        return ESP_ERR_INVALID_ARG;
    }
    Key key = {};
    if (!CopyKeyIfUnlocked(&key) || !CardReady()) {
        return ESP_ERR_INVALID_STATE;
    }
    EncryptedWriter writer(FolderPath() + "/" + id + kTextExt, key);
    mbedtls_platform_zeroize(key.data(), key.size());
    writer.Write(text.data(), text.size());
    return writer.Finish() ? ESP_OK : ESP_FAIL;
}

esp_err_t LoadClip(const std::string& id, recording_service::RecordedClipPtr* clip)
{
    if (clip == nullptr || !IdIsSafe(id)) {
        return ESP_ERR_INVALID_ARG;
    }
    Key key = {};
    if (!CopyKeyIfUnlocked(&key) || !CardReady()) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t nonce[kNonceBytes] = {};
    long size = 0;
    FILE* file = OpenEncrypted(FolderPath() + "/" + id + kAudioExt, nonce, &size);
    if (file == nullptr || size < 4) {
        if (file != nullptr) {
            std::fclose(file);
        }
        mbedtls_platform_zeroize(key.data(), key.size());
        return ESP_ERR_NOT_FOUND;
    }
    CtrStream stream(key, nonce);
    mbedtls_platform_zeroize(key.data(), key.size());
    uint32_t rate = 0;
    uint8_t raw_rate[4] = {};
    if (std::fread(raw_rate, 1, sizeof(raw_rate), file) != sizeof(raw_rate)) {
        std::fclose(file);
        return ESP_FAIL;
    }
    stream.Apply(raw_rate, reinterpret_cast<uint8_t*>(&rate), sizeof(rate));
    const size_t samples = static_cast<size_t>(size - 4) / sizeof(int16_t);
    recording_service::RecordedClip::Chunk chunk;
    chunk.resize(samples);
    const size_t read = std::fread(chunk.data(), sizeof(int16_t), samples, file);
    std::fclose(file);
    stream.Apply(reinterpret_cast<const uint8_t*>(chunk.data()),
                 reinterpret_cast<uint8_t*>(chunk.data()), read * sizeof(int16_t));
    chunk.resize(read);
    recording_service::RecordedClip::ChunkList chunks;
    chunks.push_back(std::move(chunk));
    *clip = std::make_shared<recording_service::RecordedClip>(rate == 0 ? 16000 : rate, read,
                                                              std::move(chunks));
    return ESP_OK;
}

esp_err_t Delete(const std::string& id)
{
    if (!IdIsSafe(id)) {
        return ESP_ERR_INVALID_ARG;
    }
    Key key = {};
    if (!CopyKeyIfUnlocked(&key) || !CardReady()) {
        return ESP_ERR_INVALID_STATE;
    }
    mbedtls_platform_zeroize(key.data(), key.size());
    const std::string base = FolderPath() + "/" + id;
    std::remove((base + kAudioExt).c_str());
    std::remove((base + kTextExt).c_str());
    return ESP_OK;
}

}  // namespace journal_service
