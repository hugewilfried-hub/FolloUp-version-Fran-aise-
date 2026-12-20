#include "playback_service.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

#include "audio_codec.h"
#include "esp_audio_simple_dec.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "waveshare_board_config.h"
#include "esp_log.h"
#include "waveshare_board.h"

namespace playback_service {
namespace {

constexpr const char* kTag = "PlaybackService";
constexpr size_t kWavHeaderBytes = 44;
constexpr size_t kChunkSamples = 512;

std::atomic<bool> s_playing{false};
std::atomic<bool> s_stop_requested{false};
std::atomic<bool> s_paused{false};
std::atomic<float> s_media_gain{1.0f};

// Minimal validation of a canonical 44-byte PCM WAV header. Recordings are always
// written by this firmware (16 kHz mono 16-bit), so this only sanity-checks the
// RIFF/WAVE tags rather than parsing every field.
bool ValidateWavHeader(const uint8_t* header)
{
    return std::memcmp(header, "RIFF", 4) == 0 &&
           std::memcmp(header + 8, "WAVE", 4) == 0;
}

// Claims the playback slot and resolves the codec. Returns nullptr (without claiming) if
// playback is already running or the codec is missing; the caller owns clearing s_playing
// via PlayingGuard.
AudioCodec* BeginPlayback(const char* what)
{
    bool expected = false;
    if (!s_playing.compare_exchange_strong(expected, true)) {
        ESP_LOGW(kTag, "Playback already in progress; ignoring %s", what);
        return nullptr;
    }
    s_stop_requested.store(false, std::memory_order_relaxed);

    AudioCodec* codec = waveshare_board::GetAudioCodec();
    if (codec == nullptr) {
        ESP_LOGE(kTag, "Audio codec unavailable; cannot play %s", what);
        s_playing.store(false, std::memory_order_relaxed);
        return nullptr;
    }
    return codec;
}

// Clears the playback flag on every return path once BeginPlayback has succeeded.
struct PlayingGuard {
    ~PlayingGuard() { s_playing.store(false, std::memory_order_relaxed); }
};

}  // namespace

bool IsPlaying()
{
    return s_playing.load(std::memory_order_relaxed);
}

void Stop()
{
    if (s_playing.load(std::memory_order_relaxed)) {
        s_stop_requested.store(true, std::memory_order_relaxed);
    }
}

esp_err_t PlayFile(const char* path)
{
    if (path == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }

    AudioCodec* codec = BeginPlayback(path);
    if (codec == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    PlayingGuard playing_guard;

    FILE* file = fopen(path, "rb");
    if (file == nullptr) {
        ESP_LOGW(kTag, "Failed to open clip for playback: %s", path);
        return ESP_ERR_NOT_FOUND;
    }

    uint8_t header[kWavHeaderBytes] = {};
    if (fread(header, 1, sizeof(header), file) != sizeof(header) ||
        !ValidateWavHeader(header)) {
        ESP_LOGW(kTag, "Not a valid WAV clip: %s", path);
        fclose(file);
        return ESP_ERR_INVALID_ARG;
    }

    // The board keeps the codec output (and PA) enabled for its lifetime, so we
    // only stream data here — never toggle EnableOutput, or system sound cues that
    // share the output would be cut off.
    ESP_LOGI(kTag, "Playback started: %s", path);

    std::vector<int16_t> chunk(kChunkSamples, 0);
    esp_err_t result = ESP_OK;
    size_t total_samples = 0;
    while (!s_stop_requested.load(std::memory_order_relaxed)) {
        const size_t samples_read =
            fread(chunk.data(), sizeof(int16_t), chunk.size(), file);
        if (samples_read == 0) {
            break;  // End of clip.
        }
        if (!codec->OutputData(chunk.data(), samples_read)) {
            ESP_LOGW(kTag, "Codec output failed during playback of %s", path);
            result = ESP_FAIL;
            break;
        }
        total_samples += samples_read;
    }

    fclose(file);
    ESP_LOGI(kTag, "Playback finished: %s samples=%u stopped=%d",
             path, static_cast<unsigned>(total_samples),
             s_stop_requested.load(std::memory_order_relaxed) ? 1 : 0);
    return result;
}

namespace {

bool HasExtension(const char* path, const char* extension)
{
    const size_t path_length = std::strlen(path);
    const size_t length = std::strlen(extension);
    if (path_length < length) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        const char c = path[path_length - length + i];
        if ((c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c) != extension[i]) {
            return false;
        }
    }
    return true;
}

// Streaming conversion to the codec's 16 kHz mono: stereo is averaged, the rate is changed
// by linear interpolation between consecutive input frames.
class MonoResampler {
public:
    void Configure(uint32_t input_rate, uint8_t channels)
    {
        step_ = static_cast<double>(input_rate) / WAVESHARE_AUDIO_SAMPLE_RATE_HZ;
        channels_ = channels == 0 ? 1 : channels;
        phase_ = 0.0;
        have_previous_ = false;
    }

    // Appends the converted samples of `frames` interleaved input frames to `out`.
    void Process(const int16_t* input, size_t frames, std::vector<int16_t>* out)
    {
        for (size_t i = 0; i < frames; ++i) {
            int32_t sum = 0;
            for (uint8_t c = 0; c < channels_; ++c) {
                sum += input[i * channels_ + c];
            }
            const int16_t sample = static_cast<int16_t>(sum / channels_);
            if (!have_previous_) {
                previous_ = sample;
                have_previous_ = true;
            }
            // Output samples falling between previous_ (0) and sample (1).
            while (phase_ < 1.0) {
                out->push_back(static_cast<int16_t>(previous_ + (sample - previous_) * phase_));
                phase_ += step_;
            }
            phase_ -= 1.0;
            previous_ = sample;
        }
    }

private:
    double step_ = 1.0;
    double phase_ = 0.0;
    uint8_t channels_ = 1;
    int16_t previous_ = 0;
    bool have_previous_ = false;
};

}  // namespace

// Gain with a peak limiter: fast attack, ~0.2 s release, so a boost raises quiet speech
// without crackling on the loud parts.
class GainLimiter {
public:
    void Process(std::vector<int16_t>* samples, float gain)
    {
        if (gain == 1.0f && envelope_ < 1.0f) {
            return;
        }
        constexpr float kCeiling = 30000.0f;
        constexpr float kRelease = 0.9997f;
        for (int16_t& sample : *samples) {
            const float value = sample * gain;
            const float level = value < 0 ? -value : value;
            envelope_ = level > envelope_ ? level : envelope_ * kRelease;
            float out = envelope_ > kCeiling ? value * (kCeiling / envelope_) : value;
            out = std::clamp(out, -32768.0f, 32767.0f);
            sample = static_cast<int16_t>(out);
        }
    }

private:
    float envelope_ = 0.0f;
};

void SetMediaGain(float gain)
{
    s_media_gain.store(std::clamp(gain, 0.0f, 4.0f), std::memory_order_relaxed);
}

void SetPaused(bool paused)
{
    s_paused.store(paused, std::memory_order_relaxed);
}

bool IsPaused()
{
    return s_paused.load(std::memory_order_relaxed);
}

esp_err_t PlayMediaFile(const char* path, const std::function<bool()>& cancelled,
                        bool* stopped_early)
{
    auto should_stop = [&cancelled]() {
        return s_stop_requested.load(std::memory_order_relaxed) || (cancelled && cancelled());
    };
    if (stopped_early != nullptr) {
        *stopped_early = false;
    }
    if (path == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_audio_simple_dec_type_t type = ESP_AUDIO_SIMPLE_DEC_TYPE_NONE;
    if (HasExtension(path, ".mp3")) {
        type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
    } else if (HasExtension(path, ".wav")) {
        type = ESP_AUDIO_SIMPLE_DEC_TYPE_WAV;
    } else {
        ESP_LOGW(kTag, "Unsupported audio format: %s", path);
        return ESP_ERR_NOT_SUPPORTED;
    }

    AudioCodec* codec = BeginPlayback(path);
    if (codec == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    PlayingGuard playing_guard;
    s_paused.store(false, std::memory_order_relaxed);

    FILE* file = fopen(path, "rb");
    if (file == nullptr) {
        ESP_LOGW(kTag, "Cannot open %s", path);
        return ESP_ERR_NOT_FOUND;
    }

    esp_audio_simple_dec_cfg_t cfg = {
        .dec_type = type,
        .dec_cfg = nullptr,
        .cfg_size = 0,
        .use_frame_dec = false,
    };
    esp_audio_simple_dec_handle_t decoder = nullptr;
    if (esp_audio_simple_dec_open(&cfg, &decoder) != ESP_AUDIO_ERR_OK || decoder == nullptr) {
        fclose(file);
        ESP_LOGW(kTag, "Cannot open the decoder for %s", path);
        return ESP_FAIL;
    }

    constexpr size_t kInputBytes = 4096;
    std::vector<uint8_t> input(kInputBytes);
    std::vector<uint8_t> decoded(8192);
    std::vector<int16_t> output;
    output.reserve(4096);
    MonoResampler resampler;
    GainLimiter limiter;
    bool info_ready = false;
    esp_err_t result = ESP_OK;
    ESP_LOGI(kTag, "Media playback started: %s", path);

    bool end_of_file = false;
    while (!end_of_file && result == ESP_OK) {
        const size_t read = fread(input.data(), 1, input.size(), file);
        end_of_file = read < input.size();
        esp_audio_simple_dec_raw_t raw = {
            .buffer = input.data(),
            .len = static_cast<uint32_t>(read),
            .eos = end_of_file,
            .consumed = 0,
            .frame_recover = ESP_AUDIO_SIMPLE_DEC_RECOVERY_NONE,
        };
        do {
            if (should_stop()) {
                break;
            }
            esp_audio_simple_dec_out_t out = {
                .buffer = decoded.data(),
                .len = static_cast<uint32_t>(decoded.size()),
                .needed_size = 0,
                .decoded_size = 0,
            };
            const esp_audio_err_t ret = esp_audio_simple_dec_process(decoder, &raw, &out);
            if (ret == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                decoded.resize(out.needed_size);
                continue;
            }
            if (ret != ESP_AUDIO_ERR_OK) {
                ESP_LOGW(kTag, "Decode error %d in %s", static_cast<int>(ret), path);
                result = ESP_FAIL;
                break;
            }
            if (out.decoded_size > 0) {
                if (!info_ready) {
                    esp_audio_simple_dec_info_t info = {};
                    if (esp_audio_simple_dec_get_info(decoder, &info) != ESP_AUDIO_ERR_OK ||
                        info.bits_per_sample != 16 || info.channel == 0 || info.sample_rate == 0) {
                        ESP_LOGW(kTag, "Unsupported audio stream in %s", path);
                        result = ESP_ERR_NOT_SUPPORTED;
                        break;
                    }
                    resampler.Configure(info.sample_rate, info.channel);
                    info_ready = true;
                    ESP_LOGI(kTag, "Stream: %u Hz, %u channel(s)", static_cast<unsigned>(info.sample_rate),
                             static_cast<unsigned>(info.channel));
                }
                output.clear();
                esp_audio_simple_dec_info_t info = {};
                (void)esp_audio_simple_dec_get_info(decoder, &info);
                const size_t frames = out.decoded_size / sizeof(int16_t) / std::max<uint8_t>(1, info.channel);
                resampler.Process(reinterpret_cast<const int16_t*>(out.buffer), frames, &output);
                limiter.Process(&output, s_media_gain.load(std::memory_order_relaxed));
                for (size_t offset = 0; offset < output.size() && result == ESP_OK;) {
                    while (s_paused.load(std::memory_order_relaxed) && !should_stop()) {
                        vTaskDelay(pdMS_TO_TICKS(50));
                    }
                    if (should_stop()) {
                        break;
                    }
                    const size_t batch = std::min(kChunkSamples, output.size() - offset);
                    if (!codec->OutputData(output.data() + offset, batch)) {
                        result = ESP_FAIL;
                    }
                    offset += batch;
                }
            }
            if (raw.consumed == 0 && out.decoded_size == 0) {
                break;  // needs more input
            }
            raw.buffer += raw.consumed;
            raw.len -= raw.consumed;
            raw.consumed = 0;
        } while (raw.len > 0 && result == ESP_OK);
        if (should_stop()) {
            break;
        }
    }

    esp_audio_simple_dec_close(decoder);
    fclose(file);
    s_paused.store(false, std::memory_order_relaxed);
    const bool stopped = should_stop();
    if (stopped_early != nullptr) {
        *stopped_early = stopped;
    }
    ESP_LOGI(kTag, "Media playback finished: %s stopped=%d result=%s", path, stopped ? 1 : 0,
             esp_err_to_name(result));
    return result;
}

esp_err_t PlayClip(const recording_service::RecordedClipPtr& clip)
{
    if (clip == nullptr || clip->empty()) {
        return ESP_ERR_INVALID_ARG;
    }

    AudioCodec* codec = BeginPlayback("in-memory clip");
    if (codec == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    PlayingGuard playing_guard;

    ESP_LOGI(kTag, "Clip playback started: %u samples (%u ms)",
             static_cast<unsigned>(clip->sample_count()),
             static_cast<unsigned>(clip->duration_ms()));

    // ForEachChunk has no way to break out, so once stopped or failed the remaining
    // chunks fall through as no-ops rather than being written to the codec.
    esp_err_t result = ESP_OK;
    size_t total_samples = 0;
    clip->ForEachChunk([&](const int16_t* samples, size_t count) {
        if (result != ESP_OK || samples == nullptr) {
            return;
        }
        // Match PlayFile's write size rather than handing the codec whole capture
        // chunks, whose length is set by the recorder, not by what the codec wants.
        for (size_t offset = 0; offset < count; offset += kChunkSamples) {
            if (s_stop_requested.load(std::memory_order_relaxed)) {
                return;
            }
            const size_t batch = std::min(kChunkSamples, count - offset);
            if (!codec->OutputData(samples + offset, batch)) {
                ESP_LOGW(kTag, "Codec output failed during clip playback");
                result = ESP_FAIL;
                return;
            }
            total_samples += batch;
        }
    });

    ESP_LOGI(kTag, "Clip playback finished: samples=%u stopped=%d",
             static_cast<unsigned>(total_samples),
             s_stop_requested.load(std::memory_order_relaxed) ? 1 : 0);
    return result;
}

}  // namespace playback_service
