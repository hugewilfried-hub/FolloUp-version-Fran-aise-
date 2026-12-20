#include "story_page_runtime.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "epaper_ui/font_renderer.h"
#include "epaper_ui/reader_page.h"
#include "esp_log.h"
#include "esp_random.h"
#include "followup_task_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "page_navigation/navigation_model.h"
#include "page_navigation/page_focus_projection.h"
#include "page_navigation/roving_focus.h"
#include "nvs.h"
#include "playback_service.h"
#include "sound_preferences.h"
#include "story_service.h"
#include "ui_refresh_runtime.h"

namespace story_page_runtime {
namespace {

using page_navigation::NavigationItemRole;
using page_navigation::NavigationItemSection;

constexpr const char* kTag = "StoryPage";
constexpr uint32_t kOpenStackBytes = 6144;
// Picture decoding and the MP3 decoder both need room.
constexpr uint32_t kPlayerStackBytes = 16384;
// Picture box of the story view: full width, 4:3 (the STUdio picture ratio).
constexpr int kPictureWidth = 480;
constexpr int kPictureHeight = 360;
// Partial refreshes leave a ghost of the previous picture; a full one now and then clears it.
constexpr int kFullRefreshEvery = 4;
constexpr auto kLibraryRowRole = design::TypographyRole::kLabelMediumBold;
constexpr int kLibraryRowPadding = 2 * design::menu_item::kHorizontalPadding;
constexpr int kBadgeReserve = 120;

// Story volume: 5 levels, applied as a software gain while the speaker runs at full codec
// volume. Level 4 is the recording as is; level 5 boosts it (with a limiter).
constexpr const char* kNvsNamespace = "story";
constexpr const char* kVolumeKey = "volume";
constexpr int kVolumeLevels = 5;
constexpr int kDefaultVolumeLevel = 4;
constexpr float kGainForLevel[kVolumeLevels + 1] = {0.0f, 0.25f, 0.4f, 0.6f, 1.0f, 1.8f};

enum class Mode : uint8_t {
    kLibrary,
    kOpening,  // unzipping / reading story.json (worker running)
    kPlaying,
};

std::mutex s_mutex;
std::vector<story_service::StoryEntry> s_stories;
esp_err_t s_list_result = ESP_OK;
page_navigation::NavigationModel s_navigation = {};
page_navigation::RovingFocus s_focus = {};
int s_window_first = 0;

Mode s_mode = Mode::kLibrary;
std::string s_message;
std::atomic<bool> s_open_active{false};
int s_volume_level = 0;  // 0 = not read from NVS yet
bool s_show_volume = false;  // "Volume n/5" until the next step
int VolumeLevelLocked();

// Open story
story_service::StoryPack s_pack;
int s_stage = -1;          // stage shown now
int s_action = -1;         // menu (action node) the stage was reached from, for the wheel
int s_option = 0;          // its option index
int s_pending_stage = -1;  // stage the player must go to next
std::shared_ptr<const epaper_ui::ReaderPicture> s_picture;
bool s_stage_loading = false;
int s_changes_since_full = 0;
std::atomic<uint32_t> s_generation{0};  // bumped on every stage change: cancels the sound
std::atomic<bool> s_player_quit{false};
std::atomic<bool> s_player_active{false};
TaskHandle_t s_player_task = nullptr;

int PortraitWidth()
{
    return display_service::PortraitWidth();
}

int PortraitHeight()
{
    return display_service::PortraitHeight();
}

std::string TruncateToWidth(design::TypographyRole role, const std::string& text, int max_width)
{
    if (max_width <= 0 || epaper_ui::MeasureText(role, text) <= max_width) {
        return text;
    }
    const std::string ellipsis = "…";
    const int ellipsis_width = epaper_ui::MeasureText(role, ellipsis);
    std::string result;
    size_t index = 0;
    while (index < text.size()) {
        size_t next = index + 1;
        while (next < text.size() && (static_cast<unsigned char>(text[next]) & 0xC0) == 0x80) {
            ++next;
        }
        const std::string candidate = result + text.substr(index, next - index);
        if (epaper_ui::MeasureText(role, candidate) + ellipsis_width > max_width) {
            break;
        }
        result = candidate;
        index = next;
    }
    return result + ellipsis;
}

int FocusedStoryLocked()
{
    const page_navigation::NavigationItemDescriptor* item = s_navigation.ItemAt(s_focus.index());
    if (item == nullptr || item->role != NavigationItemRole::kReaderBook) {
        return -1;
    }
    return item->item_index;
}

bool IsRoleFocusedLocked(NavigationItemRole role)
{
    return s_navigation.IsRoleSelected(s_focus.index(), role);
}

footer_runtime::FooterFocusItem FooterItemForSelectedIndex(int selected_index)
{
    switch (selected_index) {
        case 0:
            return footer_runtime::FooterFocusItem::kHome;
        case 1:
            return footer_runtime::FooterFocusItem::kSettings;
        case 2:
            return footer_runtime::FooterFocusItem::kWifi;
        case 3:
            return footer_runtime::FooterFocusItem::kTime;
        case 4:
            return footer_runtime::FooterFocusItem::kSticky;
        default:
            return footer_runtime::FooterFocusItem::kNone;
    }
}

footer_runtime::ProjectionState BuildFooterProjectionStateLocked()
{
    footer_runtime::ProjectionState state = {};
    if (s_mode != Mode::kLibrary) {
        return state;
    }
    const page_navigation::PageFocusProjection projection = page_navigation::ProjectPageFocus(
        s_navigation, NavigationItemSection::kReaderLibraryList, s_focus.index(), -1, -1);
    state.focused_item = FooterItemForSelectedIndex(projection.footer_selected_index);
    return state;
}

void ReloadLibraryLocked()
{
    s_list_result = story_service::ListStories(&s_stories);
    // The story list uses the same navigation shape as the book list.
    s_navigation =
        page_navigation::BuildReaderLibraryNavigationModel(static_cast<int>(s_stories.size()));
    const int initial = s_stories.empty() ? s_navigation.IndexOfRole(NavigationItemRole::kFooterHome)
                                          : 0;
    s_focus.Configure(s_navigation.item_count, std::max(0, initial));
    s_window_first = 0;
}

epaper_ui::ReaderPageState BuildLibraryStateLocked()
{
    epaper_ui::ReaderPageState state = {};
    state.mode = epaper_ui::ReaderPageMode::kLibrary;
    state.title_text = "Histoires";

    const int rows = epaper_ui::ReaderLibraryVisibleRows(PortraitWidth(), PortraitHeight());
    const int count = static_cast<int>(s_stories.size());
    const int focused = FocusedStoryLocked();
    if (focused >= 0) {
        if (focused < s_window_first) {
            s_window_first = focused;
        } else if (focused >= s_window_first + rows) {
            s_window_first = focused - rows + 1;
        }
    }
    s_window_first = std::clamp(s_window_first, 0, std::max(0, count - rows));

    const int row_width = PortraitWidth() - (2 * design::spacing::k16) - kLibraryRowPadding;
    const int last = std::min(count, s_window_first + rows);
    for (int i = s_window_first; i < last; ++i) {
        const story_service::StoryEntry& story = s_stories[static_cast<size_t>(i)];
        epaper_ui::MenuItemState item = {};
        item.shows_badge = !story.installed;
        if (item.shows_badge) {
            item.badge.label_text = "Nouvelle";
        }
        state.item_checks.push_back(-1);
        item.label_text = TruncateToWidth(kLibraryRowRole, story.display_name,
                                          row_width - (item.shows_badge ? kBadgeReserve : 0));
        item.selected = i == focused;
        state.items.push_back(std::move(item));
    }
    state.more_above = s_window_first > 0;
    state.more_below = last < count;

    if (!s_message.empty()) {
        state.message_text = s_message;
    } else if (s_list_result == ESP_ERR_INVALID_STATE) {
        state.message_text =
            "Carte SD indisponible.\nSi l'OTG est actif, quittez-le dans Réglages.";
    } else if (s_stories.empty()) {
        state.message_text =
            "Aucune histoire pour l'instant.\n"
            "Copiez des packs d'histoires (.zip au format STUdio) dans le dossier "
            "« Histoires » de la carte SD : Réglages, Activer l'OTG, puis branchez la carte "
            "au PC.";
    }
    return state;
}

std::string HintsForStageLocked(const story_service::StoryStage& stage)
{
    std::string hints;
    auto add = [&hints](const char* line) {
        if (!hints.empty()) {
            hints += '\n';
        }
        hints += line;
    };
    if (stage.wheel && s_action >= 0 &&
        s_pack.actions[static_cast<size_t>(s_action)].options.size() > 1) {
        add("HAUT / BAS : choisir");
    }
    add("HAUT maintenu : volume");
    if (stage.ok_enabled && stage.ok.action >= 0) {
        add("FN : valider");
    }
    if (!stage.audio.empty()) {
        add("FN maintenu : pause");
    }
    if (stage.home_enabled) {
        add("BOOT : retour");
    }
    add("BAS maintenu : quitter l'histoire");
    return hints;
}

epaper_ui::ReaderPageState BuildPlayingStateLocked()
{
    epaper_ui::ReaderPageState state = {};
    state.mode = epaper_ui::ReaderPageMode::kStory;
    state.picture = s_picture;
    state.book_label = s_pack.title;
    if (s_stage >= 0 && s_stage < static_cast<int>(s_pack.stages.size())) {
        state.story_hint = HintsForStageLocked(s_pack.stages[static_cast<size_t>(s_stage)]);
    }
    if (s_show_volume) {
        state.page_label = "Volume " + std::to_string(VolumeLevelLocked()) + " / " +
                           std::to_string(kVolumeLevels);
    } else if (playback_service::IsPaused()) {
        state.page_label = "En pause";
    } else if (s_stage_loading) {
        state.page_label = "…";
    }
    return state;
}

epaper_ui::ReaderPageState BuildStateLocked()
{
    return s_mode == Mode::kPlaying ? BuildPlayingStateLocked() : BuildLibraryStateLocked();
}

bool ScreenActive()
{
    return display_service::GetCurrentScreen() == display_service::ScreenId::kStories;
}

void RequestRefresh(display_service::RefreshMode mode)
{
    if (!ScreenActive()) {
        return;
    }
    (void)UpdateDisplayStateAndRequestRefresh(display_service::RefreshRequest{
        .refresh_mode = mode,
        .scope = display_service::RefreshScope::kScreen,
    });
}

// ---- Story navigation ---------------------------------------------------------------------

void NotifyPlayer()
{
    if (s_player_task != nullptr) {
        xTaskNotifyGive(s_player_task);
    }
}

// Asks the player to show `stage` (cuts the current sound).
void GoToStageLocked(int stage)
{
    s_show_volume = false;
    s_pending_stage = stage;
    s_generation.fetch_add(1, std::memory_order_acq_rel);
    playback_service::SetPaused(false);
    NotifyPlayer();
}

// Follows a transition to one of an action node's options. Returns false when there is none.
bool FollowTransitionLocked(const story_service::StoryTransition& transition)
{
    if (transition.action < 0 || transition.action >= static_cast<int>(s_pack.actions.size())) {
        return false;
    }
    const std::vector<int>& options = s_pack.actions[static_cast<size_t>(transition.action)].options;
    if (options.empty()) {
        return false;
    }
    int option = transition.option;
    if (option < 0) {
        option = static_cast<int>(esp_random() % options.size());
    }
    option = std::min(option, static_cast<int>(options.size()) - 1);
    s_action = transition.action;
    s_option = option;
    GoToStageLocked(options[static_cast<size_t>(option)]);
    return true;
}

int VolumeLevelLocked()
{
    if (s_volume_level == 0) {
        s_volume_level = kDefaultVolumeLevel;
        nvs_handle_t handle = 0;
        if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) == ESP_OK) {
            uint8_t value = 0;
            if (nvs_get_u8(handle, kVolumeKey, &value) == ESP_OK) {
                s_volume_level = std::clamp(static_cast<int>(value), 1, kVolumeLevels);
            }
            nvs_close(handle);
        }
    }
    return s_volume_level;
}

void SaveVolumeLevel(int level)
{
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &handle) == ESP_OK) {
        (void)nvs_set_u8(handle, kVolumeKey, static_cast<uint8_t>(level));
        (void)nvs_commit(handle);
        nvs_close(handle);
    }
}

// Speaker at full codec volume + the story's own gain while a story is open.
void ApplyStoryVolumeLocked(bool open)
{
    if (open) {
        sound_preferences::SetFullOutputVolume(true);
        playback_service::SetMediaGain(kGainForLevel[VolumeLevelLocked()]);
    } else {
        playback_service::SetMediaGain(1.0f);
        sound_preferences::SetFullOutputVolume(false);
    }
}

// Stops the player and goes back to the list. Caller refreshes.
void CloseStoryLocked()
{
    ApplyStoryVolumeLocked(false);
    s_show_volume = false;
    s_player_quit.store(true, std::memory_order_release);
    s_generation.fetch_add(1, std::memory_order_acq_rel);
    playback_service::SetPaused(false);
    NotifyPlayer();
    s_mode = Mode::kLibrary;
    s_stage = -1;
    s_action = -1;
    s_pending_stage = -1;
    s_picture.reset();
    s_pack = {};
    s_message.clear();
}

void ExitToLibrary()
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode != Mode::kPlaying) {
            return;
        }
        CloseStoryLocked();
        ReloadLibraryLocked();
    }
    footer_runtime::SetProjectionState(BuildFooterProjectionState());
    (void)footer_runtime::UpdateDisplayState();
    RequestRefresh(display_service::RefreshMode::kFull);
}

// ---- Player ------------------------------------------------------------------------------

std::shared_ptr<const epaper_ui::ReaderPicture> LoadStagePicture(const std::string& path)
{
    story_service::StoryBitmap bitmap;
    if (story_service::LoadPicture(path, kPictureWidth, kPictureHeight, &bitmap) != ESP_OK) {
        return nullptr;
    }
    auto picture = std::make_shared<epaper_ui::ReaderPicture>();
    picture->width = bitmap.width;
    picture->height = bitmap.height;
    picture->bits = std::move(bitmap.bits);
    return picture;
}

// What happens when a stage's sound is over: autoplay stages move on by themselves.
// Returns true when the story is over (back to the list).
bool OnStageEndedLocked()
{
    if (s_stage < 0 || s_stage >= static_cast<int>(s_pack.stages.size())) {
        return false;
    }
    const story_service::StoryStage& stage = s_pack.stages[static_cast<size_t>(s_stage)];
    if (!stage.autoplay) {
        return false;  // waits for a button
    }
    if (FollowTransitionLocked(stage.ok)) {
        return false;
    }
    if (FollowTransitionLocked(stage.home)) {
        return false;
    }
    return true;
}

void PlayerTask(void*)
{
    for (;;) {
        int stage_index = -1;
        uint32_t generation = 0;
        std::string image_path;
        std::string audio_path;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (s_player_quit.load(std::memory_order_acquire)) {
                break;
            }
            if (s_pending_stage >= 0 && s_pending_stage < static_cast<int>(s_pack.stages.size())) {
                stage_index = s_pending_stage;
                s_pending_stage = -1;
                generation = s_generation.load(std::memory_order_acquire);
                const story_service::StoryStage& stage = s_pack.stages[static_cast<size_t>(stage_index)];
                if (!stage.image.empty()) {
                    image_path = story_service::AssetPath(s_pack, stage.image);
                }
                if (!stage.audio.empty()) {
                    audio_path = story_service::AssetPath(s_pack, stage.audio);
                }
                s_stage_loading = true;
            }
        }
        if (stage_index < 0) {
            (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
            continue;
        }

        std::shared_ptr<const epaper_ui::ReaderPicture> picture;
        if (!image_path.empty()) {
            picture = LoadStagePicture(image_path);
        }
        display_service::RefreshMode refresh_mode = display_service::RefreshMode::kPartial;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (s_player_quit.load() || generation != s_generation.load()) {
                continue;  // the child already moved on
            }
            s_stage = stage_index;
            s_stage_loading = false;
            // Keep the picture of the previous step when this one has none (menus often
            // only talk).
            if (!image_path.empty()) {
                s_picture = picture;
            }
            if (++s_changes_since_full >= kFullRefreshEvery) {
                s_changes_since_full = 0;
                refresh_mode = display_service::RefreshMode::kFull;
            }
        }
        RequestRefresh(refresh_mode);

        bool stopped = false;
        if (!audio_path.empty()) {
            const esp_err_t err = playback_service::PlayMediaFile(
                audio_path.c_str(),
                [generation]() {
                    return s_player_quit.load(std::memory_order_relaxed) ||
                           s_generation.load(std::memory_order_relaxed) != generation;
                },
                &stopped);
            if (err == ESP_ERR_NOT_SUPPORTED) {
                ESP_LOGW(kTag, "Sound format not supported: %s", audio_path.c_str());
            }
        }
        if (stopped) {
            continue;
        }
        bool story_over = false;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (!s_player_quit.load() && generation == s_generation.load()) {
                story_over = OnStageEndedLocked();
            }
        }
        if (story_over) {
            ESP_LOGI(kTag, "Story over");
            ExitToLibrary();
        }
    }
    ESP_LOGI(kTag, "Player stopped");
    s_player_task = nullptr;
    s_player_active.store(false, std::memory_order_release);
    vTaskDelete(nullptr);
}

// ---- Opening a story ---------------------------------------------------------------------

struct OpenArgs {
    story_service::StoryEntry entry;
};

void SetMessageAndRefresh(const std::string& message)
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_message = message;
    }
    RequestRefresh(display_service::RefreshMode::kPartial);
}

void OpenWorker(void* raw_args)
{
    std::unique_ptr<OpenArgs> args(static_cast<OpenArgs*>(raw_args));
    story_service::StoryEntry entry = args->entry;
    esp_err_t err = ESP_OK;

    if (!entry.installed) {
        SetMessageAndRefresh("Installation de « " + entry.display_name + " »…");
        int last_step = 0;
        err = story_service::InstallStory(&entry, [&last_step, &entry](int percent) {
            // A partial refresh every 20 % is enough to show it is moving.
            const int step = percent / 20;
            if (step > last_step && percent < 100) {
                last_step = step;
                SetMessageAndRefresh("Installation de « " + entry.display_name + " »… " +
                                     std::to_string(percent) + " %");
            }
        });
    }

    story_service::StoryPack pack;
    if (err == ESP_OK) {
        err = story_service::LoadStory(entry, &pack);
    }

    // A previous player may still be winding down.
    for (int i = 0; i < 40 && s_player_active.load(std::memory_order_acquire); ++i) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    bool start_player = false;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (err != ESP_OK || pack.stages.empty() || s_player_active.load()) {
            ESP_LOGW(kTag, "Cannot open \"%s\": %s", entry.display_name.c_str(),
                     esp_err_to_name(err));
            s_mode = Mode::kLibrary;
            ReloadLibraryLocked();
            s_message = err == ESP_ERR_NOT_SUPPORTED
                            ? "Cette histoire n'est pas au format STUdio lisible (pack "
                              "protégé ou autre format)."
                        : err == ESP_ERR_NO_MEM
                            ? "Pas assez de mémoire pour ouvrir cette histoire."
                            : "Impossible d'ouvrir cette histoire. Le fichier est peut-être "
                              "abîmé ou la carte SD est pleine.";
        } else {
            if (pack.title.empty()) {
                pack.title = entry.display_name;
            }
            s_pack = std::move(pack);
            s_mode = Mode::kPlaying;
            ApplyStoryVolumeLocked(true);
            s_show_volume = false;
            s_message.clear();
            s_stage = -1;
            s_action = -1;
            s_option = 0;
            s_picture.reset();
            s_changes_since_full = 0;
            s_pending_stage = 0;  // the pack's first stage
            s_generation.fetch_add(1);
            s_player_quit.store(false);
            s_player_active.store(true);
            start_player = true;
        }
    }
    if (start_player) {
        TaskHandle_t handle = nullptr;
        const BaseType_t created = xTaskCreatePinnedToCore(
            PlayerTask, "story_player", kPlayerStackBytes, nullptr,
            followup_task_config::kPriorityStorage, &handle, followup_task_config::kAppCore);
        std::lock_guard<std::mutex> lock(s_mutex);
        if (created != pdPASS) {
            s_player_active.store(false);
            s_mode = Mode::kLibrary;
            s_pack = {};
            s_message = "Impossible de lancer l'histoire (mémoire insuffisante).";
        } else {
            s_player_task = handle;
            xTaskNotifyGive(handle);
        }
    }
    footer_runtime::SetProjectionState(BuildFooterProjectionState());
    (void)footer_runtime::UpdateDisplayState();
    RequestRefresh(display_service::RefreshMode::kFull);
    s_open_active.store(false, std::memory_order_release);
    vTaskDelete(nullptr);
}

void OpenStory(int index)
{
    std::unique_ptr<OpenArgs> args(new OpenArgs());
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (index < 0 || index >= static_cast<int>(s_stories.size())) {
            return;
        }
        bool expected = false;
        if (!s_open_active.compare_exchange_strong(expected, true)) {
            return;
        }
        args->entry = s_stories[static_cast<size_t>(index)];
        s_mode = Mode::kOpening;
        s_message = "Ouverture de « " + args->entry.display_name + " »…";
    }
    RequestRefresh(display_service::RefreshMode::kPartial);
    OpenArgs* raw = args.release();
    if (xTaskCreatePinnedToCore(OpenWorker, "story_open", kOpenStackBytes, raw,
                                followup_task_config::kPriorityStorage, nullptr,
                                followup_task_config::kAppCore) != pdPASS) {
        delete raw;
        std::lock_guard<std::mutex> lock(s_mutex);
        s_open_active.store(false);
        s_mode = Mode::kLibrary;
        s_message = "Impossible d'ouvrir l'histoire (mémoire insuffisante).";
    }
}

}  // namespace

esp_err_t UpdateDisplayState()
{
    epaper_ui::ReaderPageState state;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        state = BuildStateLocked();
    }
    return display_service::SetStoryPageState(state);
}

esp_err_t UpdateDisplayStateAndRequestRefresh(const display_service::RefreshRequest& refresh_request)
{
    return ui_refresh_runtime::Schedule(ui_refresh_runtime::SurfaceKey::kStoryPage,
                                        &UpdateDisplayState, refresh_request);
}

void ResetFocus()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_mode == Mode::kLibrary) {
        s_message.clear();
        ReloadLibraryLocked();
    }
}

page_actions::FocusMoveOutcome MoveFocus(int delta)
{
    page_actions::FocusMoveOutcome outcome = {};
    std::lock_guard<std::mutex> lock(s_mutex);
    if (delta == 0) {
        return outcome;
    }
    if (s_mode == Mode::kOpening) {
        outcome.handled = true;
        return outcome;
    }
    if (s_mode == Mode::kLibrary) {
        const footer_runtime::ProjectionState before = BuildFooterProjectionStateLocked();
        if (!s_focus.Move(delta)) {
            return outcome;
        }
        s_message.clear();
        const footer_runtime::ProjectionState after = BuildFooterProjectionStateLocked();
        outcome.handled = true;
        outcome.play_navigation_cue = true;
        outcome.apply_page_state = true;
        outcome.sync_footer_projection = before.focused_item != after.focused_item;
        return outcome;
    }

    // Playing: not handled here, so UP / DOWN reach the page as clicks and long presses
    // (TurnWheel on a click, volume on holding UP, quit on holding DOWN).
    return outcome;
}

void TurnWheel(int delta)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_mode != Mode::kPlaying || s_stage < 0 || s_action < 0 || delta == 0) {
        return;
    }
    const story_service::StoryStage& stage = s_pack.stages[static_cast<size_t>(s_stage)];
    const std::vector<int>& options = s_pack.actions[static_cast<size_t>(s_action)].options;
    if (!stage.wheel || options.size() < 2) {
        return;
    }
    const int count = static_cast<int>(options.size());
    s_option = ((s_option + (delta > 0 ? 1 : -1)) % count + count) % count;
    GoToStageLocked(options[static_cast<size_t>(s_option)]);
}

bool CycleVolume()
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode != Mode::kPlaying) {
            return false;
        }
        int level = VolumeLevelLocked() + 1;
        if (level > kVolumeLevels) {
            level = 1;
        }
        s_volume_level = level;
        SaveVolumeLevel(level);
        playback_service::SetMediaGain(kGainForLevel[level]);
        s_show_volume = true;
        ESP_LOGI(kTag, "Story volume %d/%d", level, kVolumeLevels);
    }
    RequestRefresh(display_service::RefreshMode::kPartial);
    return true;
}

ActivateResult ActivateFocusedItem()
{
    int story = -1;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode == Mode::kOpening) {
            return {ActivateIntent::kHandled, true, false};
        }
        if (s_mode == Mode::kPlaying) {
            if (playback_service::IsPaused()) {
                playback_service::SetPaused(false);
            } else if (s_stage >= 0) {
                const story_service::StoryStage& stage = s_pack.stages[static_cast<size_t>(s_stage)];
                if (stage.ok_enabled) {
                    (void)FollowTransitionLocked(stage.ok);
                }
            }
            // No click sound: it would cut into the story's own sound.
            return {ActivateIntent::kHandled, true, false};
        }
        if (IsRoleFocusedLocked(NavigationItemRole::kFooterHome)) {
            return {ActivateIntent::kShowHome, true, true};
        }
        if (IsRoleFocusedLocked(NavigationItemRole::kFooterSettings)) {
            return {ActivateIntent::kShowSettings, true, true};
        }
        if (IsRoleFocusedLocked(NavigationItemRole::kFooterWifi)) {
            return {ActivateIntent::kShowWifi, true, true};
        }
        if (IsRoleFocusedLocked(NavigationItemRole::kFooterTime)) {
            return {ActivateIntent::kShowTime, true, true};
        }
        story = FocusedStoryLocked();
        if (story < 0) {
            return {};  // e.g. the Sticky footer button: handled centrally
        }
    }
    OpenStory(story);
    return {ActivateIntent::kHandled, true, true};
}

footer_runtime::ProjectionState BuildFooterProjectionState()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return BuildFooterProjectionStateLocked();
}

bool ExitActiveControl()
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode == Mode::kOpening) {
            return true;  // swallow: the worker owns the story right now
        }
        if (s_mode != Mode::kPlaying) {
            return false;
        }
    }
    ExitToLibrary();
    return true;
}

bool IsPlaying()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_mode != Mode::kLibrary;
}

void PressHome()
{
    bool to_library = false;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode != Mode::kPlaying || s_stage < 0) {
            return;
        }
        const story_service::StoryStage& stage = s_pack.stages[static_cast<size_t>(s_stage)];
        if (!stage.home_enabled) {
            return;
        }
        // No Home transition: like the real box, back to the choice of story.
        to_library = !FollowTransitionLocked(stage.home);
    }
    if (to_library) {
        ExitToLibrary();
    }
}

bool TogglePause()
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode != Mode::kPlaying || !playback_service::IsPlaying()) {
            return false;
        }
        playback_service::SetPaused(!playback_service::IsPaused());
    }
    RequestRefresh(display_service::RefreshMode::kPartial);
    return true;
}

}  // namespace story_page_runtime
