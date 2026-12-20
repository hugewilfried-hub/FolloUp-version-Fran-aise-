#ifndef PLAYBACK_SERVICE_H_
#define PLAYBACK_SERVICE_H_

#include <functional>
#include <cstdint>

#include "esp_err.h"
#include "recording_service.h"

// Streams a recorded PCM WAV clip out through the ES8311 codec (the board-owned
// AudioCodec). Playback is a discrete, user-initiated action, so this is a simple
// blocking call intended to run on a worker task; the codec output/PA are enabled
// for the duration of the clip and disabled when it finishes.
namespace playback_service {

// True while a clip is actively being streamed to the codec.
bool IsPlaying();

// Request the current playback (if any) to stop early; PlayFile returns shortly
// after.
void Stop();

// Plays the 16 kHz mono/16-bit PCM WAV at `path` (e.g. "/sdcard/...") to the
// speaker. Blocks until the clip finishes, an error occurs, or Stop() is called.
// Returns ESP_ERR_INVALID_STATE if the codec is unavailable or already playing.
esp_err_t PlayFile(const char* path);

// Plays a clip straight from the PSRAM chunks recording_service already holds, with no
// SD round-trip. This is what the review-after-recording step uses: the clip has not been
// saved at that point, precisely so a bad take can be discarded without ever hitting the
// card. Blocks like PlayFile, and returns ESP_ERR_INVALID_STATE if the codec is
// unavailable or playback is already running.
esp_err_t PlayClip(const recording_service::RecordedClipPtr& clip);

// Plays an MP3 or WAV file of any sample rate / channel count (decoded and converted to
// the codec's 16 kHz mono on the fly), e.g. a story's sounds. Blocks like PlayFile.
// `cancelled` (optional) is polled while playing: returning true stops like Stop(), with no
// race against the start of playback. `stopped_early` (optional) is set when it was cut
// short. OGG is not supported (ESP_ERR_NOT_SUPPORTED).
esp_err_t PlayMediaFile(const char* path, const std::function<bool()>& cancelled,
                        bool* stopped_early);

// Software gain applied by PlayMediaFile (1.0 = as recorded). Above 1.0 a limiter keeps
// the peaks from clipping harshly. Takes effect immediately, even mid-file.
void SetMediaGain(float gain);

// Pauses / resumes the file being played by PlayMediaFile (it keeps its place).
void SetPaused(bool paused);
bool IsPaused();

}  // namespace playback_service

#endif  // PLAYBACK_SERVICE_H_
