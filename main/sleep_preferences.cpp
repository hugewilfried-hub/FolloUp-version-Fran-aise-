#include "sleep_preferences.h"

#include <atomic>
#include <cstddef>

#include "device_sleep_runtime.h"
#include "esp_log.h"
#include "nvs.h"

namespace sleep_preferences {
namespace {

constexpr const char* kTag = "SleepPrefs";
constexpr const char* kNvsNamespace = "sleep_prefs";
constexpr const char* kDelayKey = "delay_min";
constexpr const char* kMotionWakeKey = "motion_wake";

struct DelayOption {
    uint8_t minutes;  // 0 = never
    const char* label;
};

constexpr DelayOption kOptions[] = {
    {1, "1 min"}, {3, "3 min"}, {5, "5 min"}, {10, "10 min"}, {30, "30 min"}, {0, "Jamais"},
};
constexpr size_t kOptionCount = sizeof(kOptions) / sizeof(kOptions[0]);
constexpr size_t kDefaultOption = 1;  // 3 min

std::atomic<size_t> s_option{kDefaultOption};
std::atomic<bool> s_motion_wake{false};

void SaveU8(const char* key, uint8_t value)
{
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_u8(handle, key, value);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "Failed to save %s: %s", key, esp_err_to_name(err));
    }
}

size_t OptionForMinutes(uint8_t minutes)
{
    for (size_t i = 0; i < kOptionCount; ++i) {
        if (kOptions[i].minutes == minutes) {
            return i;
        }
    }
    return kDefaultOption;
}

}  // namespace

void Load()
{
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) == ESP_OK) {
        uint8_t minutes = 0;
        if (nvs_get_u8(handle, kDelayKey, &minutes) == ESP_OK) {
            s_option = OptionForMinutes(minutes);
        }
        uint8_t motion_wake = 0;
        if (nvs_get_u8(handle, kMotionWakeKey, &motion_wake) == ESP_OK) {
            s_motion_wake = motion_wake != 0;
        }
        nvs_close(handle);
    }
    ESP_LOGI(kTag, "Loaded: sleep delay %s, motion wake %d", SleepDelayLabel(),
             s_motion_wake.load() ? 1 : 0);
}

uint32_t SleepDelaySeconds()
{
    return static_cast<uint32_t>(kOptions[s_option.load()].minutes) * 60U;
}

const char* SleepDelayLabel()
{
    return kOptions[s_option.load()].label;
}

void CycleSleepDelay()
{
    const size_t next = (s_option.load() + 1) % kOptionCount;
    s_option = next;

    SaveU8(kDelayKey, kOptions[next].minutes);
    const esp_err_t err = device_sleep_runtime::SetSleepDelay(SleepDelaySeconds());
    ESP_LOGI(kTag, "Sleep delay set to %s (%s)", SleepDelayLabel(), esp_err_to_name(err));
}

bool MotionWakeEnabled()
{
    return s_motion_wake.load();
}

void SetMotionWakeEnabled(bool enabled)
{
    s_motion_wake = enabled;
    SaveU8(kMotionWakeKey, enabled ? 1 : 0);
    const esp_err_t err = device_sleep_runtime::SetMotionWakeEnabled(enabled);
    ESP_LOGI(kTag, "Motion wake set to %d (%s)", enabled ? 1 : 0, esp_err_to_name(err));
}

}  // namespace sleep_preferences
