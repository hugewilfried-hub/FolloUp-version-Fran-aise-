#ifndef EPAPER_UI_SLEEP_SCREEN_H_
#define EPAPER_UI_SLEEP_SCREEN_H_

#include <cstdint>
#include <string>

namespace epaper_ui {

// Full-screen picture shown while the device sleeps after "Mettre en veille" (power menu):
// white on black, so it cannot be mistaken for a live page.
struct SleepScreenState {
    std::string since_text = {};  // e.g. "Depuis 18:10"
    std::string date_text = {};   // e.g. "Jeudi 17 décembre"
};

void DrawSleepScreen(uint8_t* framebuffer,
                     int raw_width,
                     int raw_height,
                     int portrait_width,
                     int portrait_height,
                     const SleepScreenState& state);

}  // namespace epaper_ui

#endif  // EPAPER_UI_SLEEP_SCREEN_H_
