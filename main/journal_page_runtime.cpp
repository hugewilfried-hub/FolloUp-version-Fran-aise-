#include "journal_page_runtime.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "epaper_ui/font_renderer.h"
#include "epaper_ui/reader_page.h"
#include "epaper_ui/select_modal.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "followup_task_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "journal_service.h"
#include "overlay_runtime.h"
#include "page_navigation/navigation_model.h"
#include "page_navigation/page_focus_projection.h"
#include "page_navigation/roving_focus.h"
#include "playback_service.h"
#include "recording_session_service.h"
#include "ui_refresh_runtime.h"

namespace journal_page_runtime {
namespace {

using page_navigation::NavigationItemRole;
using page_navigation::NavigationItemSection;

constexpr const char* kTag = "JournalPage";
constexpr const char* kTitle = "Journal intime";
constexpr auto kLibraryRowRole = design::TypographyRole::kLabelMediumBold;
constexpr auto kInfoRole = design::TypographyRole::kDetail;
constexpr int kLibraryRowPadding = 2 * design::menu_item::kHorizontalPadding;
constexpr int kMaxFailures = 5;
constexpr int64_t kLockoutUs = 60LL * 1000 * 1000;
constexpr uint32_t kPlayerStackBytes = 4096;

enum class Mode : uint8_t {
    kPin,
    kList,
    kReading,
};

enum class PinStep : uint8_t {
    kOld,      // change from Settings: type the current code
    kUnlock,   // type the code
    kChoose,   // first time: choose a code
    kConfirm,  // first time: type it again
};

enum class MenuKind : uint8_t {
    kNone,
    kNote,          // listen / delete / close
    kConfirmDelete,
    kForgotten,     // erase everything?
};

enum class NoteAction : uint8_t {
    kListen,
    kDelete,
    kList,
    kClose,
};

std::mutex s_mutex;
Mode s_mode = Mode::kPin;
PinStep s_pin_step = PinStep::kUnlock;
std::vector<int> s_digits;  // typed digits
int s_digit = 0;            // digit being chosen
std::string s_first_code;   // kConfirm: the code typed first
std::string s_old_code;     // change: the current code, checked
bool s_change_requested = false;  // Settings asked to change the code
bool s_change_pending_show = false;  // app_shell has to show the journal screen
bool s_changing = false;          // the code screen is changing the code
std::string s_pin_message;  // error or help under the boxes
int s_failures = 0;
int64_t s_locked_until_us = 0;

std::vector<journal_service::Entry> s_entries;
esp_err_t s_list_result = ESP_OK;
page_navigation::NavigationModel s_navigation = {};
page_navigation::RovingFocus s_focus = {};
int s_window_first = 0;
std::string s_message;

int s_open_index = -1;
std::vector<uint32_t> s_page_starts;
int s_page = 0;

MenuKind s_menu_kind = MenuKind::kNone;
std::vector<NoteAction> s_note_actions;
int s_menu_index = -1;
std::atomic<bool> s_playing{false};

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
    while (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }
    return result + ellipsis;
}

std::string DateLabel(int64_t unix_seconds)
{
    if (unix_seconds <= 0) {
        return "Note";
    }
    const time_t when = static_cast<time_t>(unix_seconds);
    struct tm local = {};
    localtime_r(&when, &local);
    char label[32] = {};
    std::strftime(label, sizeof(label), "%d/%m/%Y %Hh%M", &local);
    return label;
}

// One line for the list: the date, then the start of the note.
std::string RowLabel(const journal_service::Entry& entry)
{
    std::string text = entry.text;
    std::replace(text.begin(), text.end(), '\n', ' ');
    std::string label = DateLabel(entry.created_unix_seconds);
    if (!text.empty()) {
        label += " · " + text;
    } else if (entry.has_audio) {
        label += " · (son seul)";
    }
    return label;
}

int FocusedNoteLocked()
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
    if (s_mode != Mode::kList) {
        return state;
    }
    const page_navigation::PageFocusProjection projection = page_navigation::ProjectPageFocus(
        s_navigation, NavigationItemSection::kReaderLibraryList, s_focus.index(), -1, -1);
    state.focused_item = FooterItemForSelectedIndex(projection.footer_selected_index);
    return state;
}

void ReloadListLocked(bool keep_focus)
{
    const int previous = keep_focus ? s_focus.index() : 0;
    s_list_result = journal_service::List(&s_entries);
    s_navigation =
        page_navigation::BuildReaderLibraryNavigationModel(static_cast<int>(s_entries.size()));
    int initial = s_entries.empty() ? s_navigation.IndexOfRole(NavigationItemRole::kFooterHome)
                                    : std::min(previous, static_cast<int>(s_entries.size()) - 1);
    s_focus.Configure(s_navigation.item_count, std::max(0, initial));
    if (!keep_focus) {
        s_window_first = 0;
    }
}

void StartPinLocked()
{
    s_mode = Mode::kPin;
    s_digits.clear();
    s_digit = 0;
    std::fill(s_first_code.begin(), s_first_code.end(), '\0');
    s_first_code.clear();
    std::fill(s_old_code.begin(), s_old_code.end(), '\0');
    s_old_code.clear();
    const bool has_code = journal_service::GetState() != journal_service::State::kNoPin;
    s_changing = s_change_requested && has_code;
    s_change_requested = false;
    s_pin_step = !has_code ? PinStep::kChoose : (s_changing ? PinStep::kOld : PinStep::kUnlock);
    s_pin_message.clear();
}

// Forgets everything decrypted (texts, open note) and shows the code screen.
void LockLocked()
{
    journal_service::Lock();
    for (journal_service::Entry& entry : s_entries) {
        std::fill(entry.text.begin(), entry.text.end(), '\0');
    }
    s_entries.clear();
    s_page_starts.clear();
    s_open_index = -1;
    s_message.clear();
    s_menu_kind = MenuKind::kNone;
    StartPinLocked();
}

std::string PinHelpLocked()
{
    switch (s_pin_step) {
        case PinStep::kOld:
            return "Changer le code.\nEntrez d'abord le code actuel.";
        case PinStep::kChoose:
            if (s_changing) {
                return "Choisissez le nouveau code à 4 chiffres.";
            }
            return "Choisissez un code à 4 chiffres.\nHAUT / BAS : changer le chiffre\nFN : chiffre "
                   "suivant";
        case PinStep::kConfirm:
            return "Tapez le même code une deuxième fois.";
        case PinStep::kUnlock:
        default:
            return "Entrez votre code.\nHAUT / BAS : changer le chiffre\nFN : chiffre suivant\n"
                   "FN maintenu : code oublié";
    }
}

epaper_ui::ReaderPageState BuildPinStateLocked()
{
    epaper_ui::ReaderPageState state = {};
    state.mode = epaper_ui::ReaderPageMode::kPin;
    state.title_text = kTitle;
    for (int i = 0; i < journal_service::kPinLength; ++i) {
        if (i < static_cast<int>(s_digits.size())) {
            state.pin_slots.push_back(-2);
        } else if (i == static_cast<int>(s_digits.size())) {
            state.pin_slots.push_back(s_digit);
        } else {
            state.pin_slots.push_back(-1);
        }
    }
    state.pin_focus = static_cast<int>(s_digits.size());
    state.message_text = s_pin_message.empty() ? PinHelpLocked() : s_pin_message;
    return state;
}

epaper_ui::ReaderPageState BuildListStateLocked()
{
    epaper_ui::ReaderPageState state = {};
    state.mode = epaper_ui::ReaderPageMode::kLibrary;
    state.title_text = kTitle;

    const int rows = epaper_ui::ReaderLibraryVisibleRows(PortraitWidth(), PortraitHeight());
    const int count = static_cast<int>(s_entries.size());
    const int focused = FocusedNoteLocked();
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
        epaper_ui::MenuItemState item = {};
        item.label_text =
            TruncateToWidth(kLibraryRowRole, RowLabel(s_entries[static_cast<size_t>(i)]), row_width);
        item.selected = i == focused;
        state.item_checks.push_back(-1);
        state.items.push_back(std::move(item));
    }
    state.more_above = s_window_first > 0;
    state.more_below = last < count;

    if (!s_message.empty()) {
        state.message_text = s_message;
    } else if (s_list_result == ESP_ERR_INVALID_STATE) {
        state.message_text = "Carte SD indisponible.\nSi l'OTG est actif, quittez-le dans Réglages.";
    } else if (s_entries.empty()) {
        state.message_text =
            "Votre journal est vide.\n"
            "Maintenez BOOT pour enregistrer une note : elle sera transcrite, chiffrée et "
            "gardée ici, jamais dans Notes.\n"
            "Le journal se verrouille dès que vous le quittez.";
    }
    return state;
}

const journal_service::Entry* OpenEntryLocked()
{
    if (s_open_index < 0 || s_open_index >= static_cast<int>(s_entries.size())) {
        return nullptr;
    }
    return &s_entries[static_cast<size_t>(s_open_index)];
}

std::string ReadingTextLocked()
{
    const journal_service::Entry* entry = OpenEntryLocked();
    if (entry == nullptr) {
        return {};
    }
    if (!entry->text.empty()) {
        return entry->text;
    }
    return "Cette note n'a pas de texte (pas de transcription).\nFN : menu, pour l'écouter.";
}

epaper_ui::ReaderPageState BuildReadingStateLocked()
{
    epaper_ui::ReaderPageState state = {};
    state.mode = epaper_ui::ReaderPageMode::kReading;
    state.text_size = epaper_ui::ReaderTextSize::kNormal;
    const journal_service::Entry* entry = OpenEntryLocked();
    if (entry == nullptr || s_page_starts.empty()) {
        return state;
    }
    const std::string text = ReadingTextLocked();
    const epaper_ui::ReaderTextMetrics metrics = epaper_ui::ReaderTextMetricsFor(
        PortraitWidth(), PortraitHeight(), epaper_ui::ReaderTextSize::kNormal);
    std::vector<epaper_ui::ReaderTextLine> lines;
    (void)epaper_ui::LayoutReaderPage(text, s_page_starts[static_cast<size_t>(s_page)], metrics,
                                      &lines);
    for (const epaper_ui::ReaderTextLine& line : lines) {
        state.lines.push_back({text.substr(line.start, line.length), line.indent});
    }
    char page_label[32] = {};
    std::snprintf(page_label, sizeof(page_label), "%d / %d", s_page + 1,
                  static_cast<int>(s_page_starts.size()));
    state.page_label = page_label;
    state.book_label = DateLabel(entry->created_unix_seconds);
    return state;
}

epaper_ui::ReaderPageState BuildStateLocked()
{
    switch (s_mode) {
        case Mode::kList:
            return BuildListStateLocked();
        case Mode::kReading:
            return BuildReadingStateLocked();
        case Mode::kPin:
        default:
            return BuildPinStateLocked();
    }
}

bool ScreenActive()
{
    return display_service::GetCurrentScreen() == display_service::ScreenId::kJournal;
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

void SyncFooterAndRefresh(display_service::RefreshMode mode)
{
    footer_runtime::SetProjectionState(BuildFooterProjectionState());
    (void)footer_runtime::UpdateDisplayState();
    RequestRefresh(mode);
}

void OpenNoteLocked(int index)
{
    s_open_index = index;
    const std::string text = ReadingTextLocked();
    const epaper_ui::ReaderTextMetrics metrics = epaper_ui::ReaderTextMetricsFor(
        PortraitWidth(), PortraitHeight(), epaper_ui::ReaderTextSize::kNormal);
    s_page_starts.clear();
    uint32_t pos = 0;
    while (pos < text.size()) {
        s_page_starts.push_back(pos);
        const uint32_t next = epaper_ui::LayoutReaderPage(text, pos, metrics, nullptr);
        if (next <= pos) {
            break;
        }
        pos = next;
    }
    if (s_page_starts.empty()) {
        s_page_starts.push_back(0);
    }
    s_page = 0;
    s_mode = Mode::kReading;
}

// ---- Code entry ----------------------------------------------------------------------------

// The 4th digit was validated: check or store the code.
void SubmitCodeLocked()
{
    std::string code;
    for (const int digit : s_digits) {
        code.push_back(static_cast<char>('0' + digit));
    }
    s_digits.clear();
    s_digit = 0;

    switch (s_pin_step) {
        case PinStep::kOld:
            if (esp_timer_get_time() < s_locked_until_us) {
                s_pin_message = "Trop d'essais : patientez 1 minute.";
            } else if (journal_service::Unlock(code)) {
                s_failures = 0;
                s_old_code = code;
                s_pin_step = PinStep::kChoose;
                s_pin_message.clear();
            } else if (++s_failures >= kMaxFailures) {
                s_failures = 0;
                s_locked_until_us = esp_timer_get_time() + kLockoutUs;
                s_pin_message = "Code incorrect.\nTrop d'essais : patientez 1 minute.";
            } else {
                s_pin_message = "Code incorrect.\nIl reste " +
                                std::to_string(kMaxFailures - s_failures) + " essai(s).";
            }
            break;
        case PinStep::kChoose:
            s_first_code = code;
            s_pin_step = PinStep::kConfirm;
            s_pin_message.clear();
            break;
        case PinStep::kConfirm:
            if (code != s_first_code) {
                s_first_code.clear();
                s_pin_step = PinStep::kChoose;
                s_pin_message = "Les deux codes sont différents.\nChoisissez à nouveau un code à 4 "
                                "chiffres.";
                break;
            }
            s_first_code.clear();
            if (s_changing) {
                const esp_err_t err = journal_service::ChangePin(s_old_code, code);
                std::fill(s_old_code.begin(), s_old_code.end(), '\0');
                s_old_code.clear();
                s_changing = false;
                if (err == ESP_OK) {
                    s_mode = Mode::kList;
                    ReloadListLocked(false);
                    s_message = "Le code a été changé.";
                } else {
                    StartPinLocked();
                    s_pin_message = "Impossible de changer le code. Réessayez.";
                }
            } else if (journal_service::SetupPin(code) == ESP_OK) {
                s_mode = Mode::kList;
                s_message.clear();
                ReloadListLocked(false);
            } else {
                s_pin_step = PinStep::kChoose;
                s_pin_message = "Impossible d'enregistrer le code. Réessayez.";
            }
            break;
        case PinStep::kUnlock:
        default:
            if (journal_service::Unlock(code)) {
                s_failures = 0;
                s_mode = Mode::kList;
                s_message.clear();
                ReloadListLocked(false);
            } else if (++s_failures >= kMaxFailures) {
                s_failures = 0;
                s_locked_until_us = esp_timer_get_time() + kLockoutUs;
                s_pin_message = "Code incorrect.\nTrop d'essais : patientez 1 minute.";
            } else {
                s_pin_message = "Code incorrect.\nIl reste " +
                                std::to_string(kMaxFailures - s_failures) + " essai(s).";
            }
            break;
    }
    std::fill(code.begin(), code.end(), '\0');
}

// ---- Recording hooks -----------------------------------------------------------------------

bool SaveTakeToJournal(const recording_service::RecordedClip& clip, std::string* id)
{
    if (journal_service::SaveClip(clip, id) != ESP_OK) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode == Mode::kList) {
            ReloadListLocked(false);
        }
    }
    RequestRefresh(display_service::RefreshMode::kPartial);
    return true;
}

bool SaveTranscriptToJournal(const std::string& id, const std::string& text)
{
    if (journal_service::SaveText(id, text) != ESP_OK) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode == Mode::kList) {
            ReloadListLocked(true);
        }
    }
    RequestRefresh(display_service::RefreshMode::kPartial);
    return true;
}

// ---- Menus ---------------------------------------------------------------------------------

void ShowModal(const epaper_ui::SelectModalState& modal, MenuKind kind)
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_menu_kind = kind;
    }
    if (overlay_runtime::ShowSelectModal(modal) != ESP_OK) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_menu_kind = MenuKind::kNone;
    }
}

void ShowNoteMenu(int index, bool reading)
{
    epaper_ui::SelectModalState modal = {};
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (index < 0 || index >= static_cast<int>(s_entries.size())) {
            return;
        }
        s_menu_index = index;
        s_note_actions.clear();
        modal.title_text = DateLabel(s_entries[static_cast<size_t>(index)].created_unix_seconds);
        if (s_entries[static_cast<size_t>(index)].has_audio) {
            modal.items.push_back({"Écouter"});
            s_note_actions.push_back(NoteAction::kListen);
        }
        modal.items.push_back({"Supprimer"});
        s_note_actions.push_back(NoteAction::kDelete);
        if (reading) {
            modal.items.push_back({"Retour à la liste"});
            s_note_actions.push_back(NoteAction::kList);
        }
        modal.items.push_back({"Fermer"});
        s_note_actions.push_back(NoteAction::kClose);
        modal.selected_index = 0;
    }
    ShowModal(modal, MenuKind::kNote);
}

void PlayerTask(void* raw)
{
    auto* clip = static_cast<recording_service::RecordedClipPtr*>(raw);
    (void)playback_service::PlayClip(*clip);
    delete clip;
    s_playing.store(false);
    vTaskDelete(nullptr);
}

void ListenTo(int index)
{
    std::string id;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (index < 0 || index >= static_cast<int>(s_entries.size())) {
            return;
        }
        id = s_entries[static_cast<size_t>(index)].id;
    }
    bool expected = false;
    if (!s_playing.compare_exchange_strong(expected, true)) {
        return;
    }
    auto* clip = new recording_service::RecordedClipPtr();
    if (journal_service::LoadClip(id, clip) != ESP_OK || !*clip ||
        xTaskCreatePinnedToCore(PlayerTask, "journal_play", kPlayerStackBytes, clip,
                                followup_task_config::kPriorityStorage, nullptr,
                                followup_task_config::kAppCore) != pdPASS) {
        delete clip;
        s_playing.store(false);
        ESP_LOGW(kTag, "Cannot play a journal note");
    }
}

}  // namespace

void Init()
{
    recording_session_service::JournalSink sink = {};
    sink.save_clip = &SaveTakeToJournal;
    sink.save_transcript = &SaveTranscriptToJournal;
    recording_session_service::SetJournalSink(sink);
}

esp_err_t UpdateDisplayState()
{
    epaper_ui::ReaderPageState state;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        state = BuildStateLocked();
    }
    return display_service::SetJournalPageState(state);
}

esp_err_t UpdateDisplayStateAndRequestRefresh(const display_service::RefreshRequest& refresh_request)
{
    return ui_refresh_runtime::Schedule(ui_refresh_runtime::SurfaceKey::kJournalPage,
                                        &UpdateDisplayState, refresh_request);
}

void ResetFocus()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    LockLocked();
}

void LockNow()
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode == Mode::kPin && s_digits.empty() &&
            journal_service::GetState() != journal_service::State::kUnlocked) {
            return;
        }
        LockLocked();
    }
    footer_runtime::SetProjectionState(BuildFooterProjectionState());
    (void)footer_runtime::UpdateDisplayState();
    (void)UpdateDisplayState();
}

bool WantsRecordings()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return ScreenActive() && s_mode != Mode::kPin &&
           journal_service::GetState() == journal_service::State::kUnlocked;
}

page_actions::FocusMoveOutcome MoveFocus(int delta)
{
    page_actions::FocusMoveOutcome outcome = {};
    display_service::RefreshMode refresh_mode = display_service::RefreshMode::kPartial;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (delta == 0) {
            return outcome;
        }
        outcome.handled = true;
        if (s_mode == Mode::kPin) {
            // UP = +1, DOWN = -1 (UP arrives as a negative delta).
            s_digit = ((s_digit - (delta > 0 ? 1 : -1)) % 10 + 10) % 10;
            outcome.play_navigation_cue = true;
        } else if (s_mode == Mode::kList) {
            const footer_runtime::ProjectionState before = BuildFooterProjectionStateLocked();
            if (!s_focus.Move(delta)) {
                outcome.handled = false;
                return outcome;
            }
            s_message.clear();
            const footer_runtime::ProjectionState after = BuildFooterProjectionStateLocked();
            outcome.play_navigation_cue = true;
            outcome.apply_page_state = true;
            outcome.sync_footer_projection = before.focused_item != after.focused_item;
            return outcome;
        } else {
            const int last = static_cast<int>(s_page_starts.size()) - 1;
            const int target = std::clamp(s_page + (delta > 0 ? 1 : -1), 0, std::max(0, last));
            if (target == s_page) {
                return outcome;
            }
            s_page = target;
            outcome.play_navigation_cue = true;
        }
    }
    RequestRefresh(refresh_mode);
    return outcome;
}

ActivateResult ActivateFocusedItem()
{
    int note = -1;
    bool reading_menu = false;
    bool full_refresh = true;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode == Mode::kPin) {
            if (esp_timer_get_time() < s_locked_until_us) {
                s_pin_message = "Trop d'essais : patientez 1 minute.";
            } else {
                s_pin_message.clear();
                s_digits.push_back(s_digit);
                s_digit = 0;
                if (static_cast<int>(s_digits.size()) >= journal_service::kPinLength) {
                    SubmitCodeLocked();
                }
            }
            full_refresh = s_mode != Mode::kPin;
        } else if (s_mode == Mode::kReading) {
            reading_menu = true;
            note = s_open_index;
        } else {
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
            note = FocusedNoteLocked();
            if (note < 0) {
                return {};
            }
            OpenNoteLocked(note);
            note = -1;
        }
    }
    if (reading_menu) {
        ShowNoteMenu(note, true);
        return {ActivateIntent::kHandled, true, true};
    }
    SyncFooterAndRefresh(full_refresh ? display_service::RefreshMode::kFull
                                      : display_service::RefreshMode::kPartial);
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
        if (s_mode == Mode::kPin) {
            if (s_digits.empty()) {
                return false;
            }
            s_digits.pop_back();
            s_digit = 0;
            s_pin_message.clear();
        } else if (s_mode == Mode::kReading) {
            s_mode = Mode::kList;
            s_open_index = -1;
            s_page_starts.clear();
        } else {
            return false;
        }
    }
    SyncFooterAndRefresh(display_service::RefreshMode::kFull);
    return true;
}

bool ShowLongPressMenu()
{
    Mode mode = Mode::kPin;
    int note = -1;
    PinStep step = PinStep::kUnlock;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        mode = s_mode;
        step = s_pin_step;
        note = mode == Mode::kReading ? s_open_index : FocusedNoteLocked();
    }
    if (mode == Mode::kPin) {
        if (step != PinStep::kUnlock) {
            return false;
        }
        epaper_ui::SelectModalState modal = {};
        modal.title_text = "Code oublié ?";
        modal.items.push_back({"Non, revenir"});
        modal.items.push_back({"Tout effacer et choisir un code"});
        modal.selected_index = 0;
        ShowModal(modal, MenuKind::kForgotten);
        return true;
    }
    if (note < 0) {
        return false;
    }
    ShowNoteMenu(note, mode == Mode::kReading);
    return true;
}

bool HandleMenuSelection(int selected_index)
{
    MenuKind kind = MenuKind::kNone;
    NoteAction action = NoteAction::kClose;
    int index = -1;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        kind = s_menu_kind;
        s_menu_kind = MenuKind::kNone;
        if (kind == MenuKind::kNone) {
            return false;
        }
        index = s_menu_index;
        if (kind == MenuKind::kNote) {
            if (selected_index < 0 || selected_index >= static_cast<int>(s_note_actions.size())) {
                return true;
            }
            action = s_note_actions[static_cast<size_t>(selected_index)];
        }
    }

    if (kind == MenuKind::kForgotten) {
        if (selected_index == 1) {
            (void)journal_service::EraseAll();
            {
                std::lock_guard<std::mutex> lock(s_mutex);
                LockLocked();
                s_pin_message = "Journal effacé.\nChoisissez un nouveau code à 4 chiffres.";
            }
            RequestRefresh(display_service::RefreshMode::kFull);
        }
        return true;
    }

    if (kind == MenuKind::kConfirmDelete) {
        if (selected_index != 1) {
            return true;
        }
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (index >= 0 && index < static_cast<int>(s_entries.size())) {
                (void)journal_service::Delete(s_entries[static_cast<size_t>(index)].id);
            }
            s_mode = Mode::kList;
            s_open_index = -1;
            s_page_starts.clear();
            ReloadListLocked(true);
            s_message = "La note a été supprimée.";
        }
        SyncFooterAndRefresh(display_service::RefreshMode::kFull);
        return true;
    }

    switch (action) {
        case NoteAction::kListen:
            ListenTo(index);
            break;
        case NoteAction::kDelete: {
            epaper_ui::SelectModalState modal = {};
            modal.title_text = "Supprimer cette note ?";
            modal.items.push_back({"Non, la garder"});
            modal.items.push_back({"Oui, la supprimer"});
            modal.selected_index = 0;
            ShowModal(modal, MenuKind::kConfirmDelete);
            break;
        }
        case NoteAction::kList:
            (void)ExitActiveControl();
            break;
        case NoteAction::kClose:
        default:
            break;
    }
    return true;
}

void RequestChangeCode()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    s_change_requested = true;
    s_change_pending_show = true;
}

bool ConsumePendingChangeCode()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    const bool pending = s_change_pending_show;
    s_change_pending_show = false;
    return pending;
}

void ForgetMenu()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    s_menu_kind = MenuKind::kNone;
}

}  // namespace journal_page_runtime
