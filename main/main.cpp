#include "app_shell.h"
#include "device_sleep_runtime.h"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs_flash.h"

namespace {

const char* ResetReasonName(esp_reset_reason_t reason)
{
    switch (reason) {
        case ESP_RST_POWERON: return "power-on";
        case ESP_RST_EXT: return "external pin";
        case ESP_RST_SW: return "software (esp_restart)";
        case ESP_RST_PANIC: return "PANIC (crash)";
        case ESP_RST_INT_WDT: return "interrupt watchdog";
        case ESP_RST_TASK_WDT: return "task watchdog";
        case ESP_RST_WDT: return "other watchdog";
        case ESP_RST_DEEPSLEEP: return "deep sleep";
        case ESP_RST_BROWNOUT: return "BROWNOUT (power dip)";
        case ESP_RST_SDIO: return "sdio";
        case ESP_RST_USB: return "usb";
        case ESP_RST_JTAG: return "jtag";
        default: return "unknown";
    }
}

// Diagnostic: why the board last restarted. Logged again 8 s after boot, because the USB
// log is usually not connected yet when the first line is printed.
void LogResetReason(void*)
{
    const esp_reset_reason_t reason = esp_reset_reason();
    ESP_LOGW("Boot", "Last reset reason: %s (%d)", ResetReasonName(reason),
             static_cast<int>(reason));
    device_sleep_runtime::LogLastSleepStep();
}

}  // namespace

extern "C" void app_main(void)
{
    LogResetReason(nullptr);
    static esp_timer_handle_t s_reset_log_timer = nullptr;
    const esp_timer_create_args_t timer_args = {
        .callback = &LogResetReason,
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "reset_log",
        .skip_unhandled_events = true,
    };
    if (esp_timer_create(&timer_args, &s_reset_log_timer) == ESP_OK) {
        (void)esp_timer_start_once(s_reset_log_timer, 8 * 1000 * 1000);
    }

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    app_shell::Run();
}
