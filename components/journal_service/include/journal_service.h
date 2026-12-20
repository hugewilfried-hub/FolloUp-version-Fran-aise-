#ifndef JOURNAL_SERVICE_H_
#define JOURNAL_SERVICE_H_

#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"
#include "recording_service.h"

// Private diary ("Journal intime"): voice notes and their transcripts, encrypted on the SD
// card and opened with a 4-digit code.
//
// Keys: a random 256-bit journal key encrypts every file (AES-256-CTR, a fresh nonce per
// file). That key is stored in NVS only wrapped by a key derived from the code (PBKDF2 with a
// per-device salt), next to a check value. Reading the SD card on a computer therefore shows
// nothing readable; the board plus the code are needed. A forgotten code cannot be recovered:
// EraseAll() deletes the journal and the keys.
//
// Files: /sdcard/Journal/<id>.son (encrypted PCM16 with its sample rate) and <id>.txt
// (encrypted UTF-8 transcript). <id> is the creation time (hex) plus a random suffix.
namespace journal_service {

inline constexpr const char* kFolderName = "Journal";
inline constexpr int kPinLength = 4;

enum class State : uint8_t {
    kNoPin,     // no code chosen yet
    kLocked,
    kUnlocked,  // journal key in RAM
};

struct Entry {
    std::string id;
    int64_t created_unix_seconds = 0;
    std::string text;  // decrypted transcript ("" when there is none)
    bool has_audio = false;
};

State GetState();

// Chooses the code (only when there is none) and unlocks. `pin` is 4 digits.
esp_err_t SetupPin(const std::string& pin);
// True when the code is right; the journal is then unlocked.
bool Unlock(const std::string& pin);
// Replaces the code (the notes stay readable); also leaves the journal unlocked.
esp_err_t ChangePin(const std::string& old_pin, const std::string& new_pin);
// Forgets the journal key (RAM wiped).
void Lock();
// Deletes every journal file and the keys: back to kNoPin.
esp_err_t EraseAll();

// All need kUnlocked and a mounted SD card (ESP_ERR_INVALID_STATE otherwise).
// Entries come newest first.
esp_err_t List(std::vector<Entry>* entries);
// Stores a take; returns its id in *id.
esp_err_t SaveClip(const recording_service::RecordedClip& clip, std::string* id);
esp_err_t SaveText(const std::string& id, const std::string& text);
esp_err_t LoadClip(const std::string& id, recording_service::RecordedClipPtr* clip);
esp_err_t Delete(const std::string& id);

}  // namespace journal_service

#endif  // JOURNAL_SERVICE_H_
