#include "reader_page_runtime.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "book_service.h"
#include "epaper_ui/font_renderer.h"
#include "epaper_ui/reader_page.h"
#include "epaper_ui/select_modal.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "followup_task_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "overlay_runtime.h"
#include "page_navigation/navigation_model.h"
#include "page_navigation/page_focus_projection.h"
#include "page_navigation/roving_focus.h"
#include "ui_refresh_runtime.h"

namespace reader_page_runtime {
namespace {

using page_navigation::NavigationItemRole;
using page_navigation::NavigationItemSection;

constexpr const char* kTag = "Reader";
constexpr const char* kNvsNamespace = "reader";
constexpr const char* kTextSizeKey = "text_size";
constexpr const char* kLastBookKey = "last_book";
// Partial refreshes leave a faint ghost of the previous page; a full refresh every few
// turns clears it.
constexpr int kFullRefreshEvery = 8;
constexpr int kSaveEvery = 5;
constexpr uint32_t kWorkerStackBytes = 6144;
constexpr auto kLibraryRowRole = design::TypographyRole::kLabelMediumBold;
constexpr auto kInfoRole = design::TypographyRole::kDetail;
constexpr int kLibraryRowPadding = 2 * design::menu_item::kHorizontalPadding;
constexpr int kBadgeReserve = 96;

enum class Mode : uint8_t {
    kLibrary,
    kLoading,  // opening a book (worker running)
    kReading,
};

enum class MenuAction : uint8_t {
    kChapters,
    kBookmarkToggle,
    kBookmarks,
    kTextSize,
    kStart,
    kLibrary,
    kDelete,
    kClose,
};

enum class MenuKind : uint8_t {
    kNone,
    kReading,        // the reading menu
    kConfirmDelete,  // "delete this book?" (0 = keep, 1 = delete)
    kBook,           // long press on a book in the library
    kBatch,          // long press while selecting several books
    kConfirmBatchDelete,
    kTextSizes,      // choose the text size (s_size_choices)
    kChapters,       // jump to a chapter (book's table of contents)
    kBookmarks,      // jump to a bookmark (s_bookmarks), last row: delete one
    kDeleteBookmark, // which bookmark to delete (s_bookmarks), last row: delete all
};

constexpr size_t kMaxBookmarks = 20;
constexpr size_t kMenuLabelChars = 34;

struct SizeChoice {
    epaper_ui::ReaderTextSize size;
    const char* label;
};
constexpr SizeChoice kSizeChoices[] = {
    {epaper_ui::ReaderTextSize::kSmall, "Petit"},
    {epaper_ui::ReaderTextSize::kNormal, "Normal"},
    {epaper_ui::ReaderTextSize::kLarge, "Grand"},
    {epaper_ui::ReaderTextSize::kXLarge, "Très grand"},
};

enum class BookAction : uint8_t {
    kResume,
    kFromStart,
    kToggleRead,
    kDelete,
    kSelectMany,
    kClose,
};

struct WorkerArgs {
    uint32_t generation = 0;
    bool load = false;  // false: re-paginate the open book (text size change)
    book_service::BookEntry book = {};
    uint32_t resume_offset = 0;
    epaper_ui::ReaderTextSize text_size = epaper_ui::ReaderTextSize::kNormal;
};

std::mutex s_mutex;
std::vector<book_service::BookEntry> s_books;
std::vector<int> s_progress;  // percent read per book, -1 when never opened
esp_err_t s_list_result = ESP_OK;
page_navigation::NavigationModel s_navigation = {};
page_navigation::RovingFocus s_focus = {};
int s_window_first = 0;

Mode s_mode = Mode::kLibrary;
bool s_busy = false;  // re-paginating the open book
std::string s_message;
int s_book_index = -1;
book_service::BookText s_text;
std::vector<uint32_t> s_page_starts;
int s_page = 0;
epaper_ui::ReaderTextSize s_text_size = epaper_ui::ReaderTextSize::kNormal;
bool s_text_size_loaded = false;
int s_turns_since_full = 0;
int s_turns_since_save = 0;
uint32_t s_generation = 0;
std::atomic<bool> s_worker_active{false};

std::vector<MenuAction> s_menu_actions;
// Bookmarks of the open book: text offsets of the marked pages, in reading order.
std::vector<uint32_t> s_bookmarks;
MenuKind s_menu_kind = MenuKind::kNone;
int s_delete_index = -1;
std::vector<BookAction> s_book_actions;
int s_book_menu_index = -1;
// Multi-selection in the library (file names of the checked books).
bool s_batch_active = false;
std::set<std::string> s_batch;

// ---- NVS -----------------------------------------------------------------------------

uint32_t HashName(const std::string& name)
{
    uint32_t hash = 2166136261U;  // FNV-1a
    for (const char c : name) {
        hash ^= static_cast<uint8_t>(c);
        hash *= 16777619U;
    }
    return hash;
}

std::string BookKey(char prefix, const std::string& file_name)
{
    char key[12] = {};
    std::snprintf(key, sizeof(key), "%c%08lx", prefix,
                  static_cast<unsigned long>(HashName(file_name)));
    return key;
}

uint32_t ReadU32(const char* key, uint32_t fallback)
{
    nvs_handle_t handle = 0;
    uint32_t value = fallback;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) == ESP_OK) {
        if (nvs_get_u32(handle, key, &value) != ESP_OK) {
            value = fallback;
        }
        nvs_close(handle);
    }
    return value;
}

void WriteU32Pairs(std::initializer_list<std::pair<std::string, uint32_t>> values)
{
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "NVS open failed: %s", esp_err_to_name(err));
        return;
    }
    for (const auto& [key, value] : values) {
        err = nvs_set_u32(handle, key.c_str(), value);
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "NVS write %s failed: %s", key.c_str(), esp_err_to_name(err));
        }
    }
    (void)nvs_commit(handle);
    nvs_close(handle);
}

void LoadTextSizeLocked()
{
    if (s_text_size_loaded) {
        return;
    }
    s_text_size_loaded = true;
    const uint32_t stored = ReadU32(kTextSizeKey, 0);
    s_text_size = stored <= 3 ? static_cast<epaper_ui::ReaderTextSize>(stored)
                              : epaper_ui::ReaderTextSize::kNormal;
}

int ProgressPercentLocked()
{
    if (s_page_starts.size() <= 1) {
        return s_page_starts.empty() ? 0 : 100;
    }
    return static_cast<int>((static_cast<int64_t>(s_page) * 100) /
                            static_cast<int64_t>(s_page_starts.size() - 1));
}

void SaveBookmarkLocked()
{
    if (s_mode != Mode::kReading || s_book_index < 0 ||
        s_book_index >= static_cast<int>(s_books.size()) || s_page_starts.empty()) {
        return;
    }
    const std::string& name = s_books[static_cast<size_t>(s_book_index)].file_name;
    const int percent = ProgressPercentLocked();
    WriteU32Pairs({
        {BookKey('o', name), s_page_starts[static_cast<size_t>(s_page)]},
        {BookKey('p', name), static_cast<uint32_t>(percent)},
        {kLastBookKey, HashName(name)},
    });
    if (s_book_index < static_cast<int>(s_progress.size())) {
        s_progress[static_cast<size_t>(s_book_index)] = percent;
    }
    s_turns_since_save = 0;
}

std::vector<uint32_t> LoadBookmarks(const std::string& file_name)
{
    std::vector<uint32_t> marks;
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return marks;
    }
    size_t length = 0;
    const std::string key = BookKey('m', file_name);
    if (nvs_get_blob(handle, key.c_str(), nullptr, &length) == ESP_OK && length > 0 &&
        length % sizeof(uint32_t) == 0 && length <= kMaxBookmarks * sizeof(uint32_t)) {
        marks.resize(length / sizeof(uint32_t));
        if (nvs_get_blob(handle, key.c_str(), marks.data(), &length) != ESP_OK) {
            marks.clear();
        }
    }
    nvs_close(handle);
    std::sort(marks.begin(), marks.end());
    return marks;
}

void SaveBookmarksLocked()
{
    if (s_book_index < 0 || s_book_index >= static_cast<int>(s_books.size())) {
        return;
    }
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    const std::string key = BookKey('m', s_books[static_cast<size_t>(s_book_index)].file_name);
    esp_err_t err = s_bookmarks.empty()
                        ? nvs_erase_key(handle, key.c_str())
                        : nvs_set_blob(handle, key.c_str(), s_bookmarks.data(),
                                       s_bookmarks.size() * sizeof(uint32_t));
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(kTag, "Bookmarks save failed: %s", esp_err_to_name(err));
    }
    (void)nvs_commit(handle);
    nvs_close(handle);
}

// ---- Helpers ---------------------------------------------------------------------------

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

int FocusedBookLocked()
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

// Scans the folder, reads each book's progress and rebuilds the navigation model.
void ReloadLibraryLocked()
{
    s_list_result = book_service::ListBooks(&s_books);
    s_progress.assign(s_books.size(), -1);
    const uint32_t last_hash = ReadU32(kLastBookKey, 0);
    int last_index = -1;
    for (size_t i = 0; i < s_books.size(); ++i) {
        const uint32_t percent = ReadU32(BookKey('p', s_books[i].file_name).c_str(), UINT32_MAX);
        if (percent != UINT32_MAX) {
            s_progress[i] = static_cast<int>(std::min<uint32_t>(percent, 100));
        }
        if (last_hash != 0 && HashName(s_books[i].file_name) == last_hash) {
            last_index = static_cast<int>(i);
        }
    }
    s_navigation =
        page_navigation::BuildReaderLibraryNavigationModel(static_cast<int>(s_books.size()));
    int initial = s_books.empty() ? s_navigation.IndexOfRole(NavigationItemRole::kFooterHome)
                                  : std::max(0, last_index);
    s_focus.Configure(s_navigation.item_count, std::max(0, initial));
    s_window_first = 0;
}

// Text range [start, end) of the current page.
std::pair<uint32_t, uint32_t> CurrentPageRangeLocked()
{
    if (s_page_starts.empty()) {
        return {0, 0};
    }
    const uint32_t start = s_page_starts[static_cast<size_t>(s_page)];
    const uint32_t end = s_page + 1 < static_cast<int>(s_page_starts.size())
                             ? s_page_starts[static_cast<size_t>(s_page + 1)]
                             : static_cast<uint32_t>(s_text.size()) + 1;
    return {start, end};
}

// Index in s_bookmarks of a bookmark on the current page, or -1.
int CurrentPageBookmarkLocked()
{
    const auto [start, end] = CurrentPageRangeLocked();
    for (size_t i = 0; i < s_bookmarks.size(); ++i) {
        if (s_bookmarks[i] >= start && s_bookmarks[i] < end) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool PageHasBookmarkLocked()
{
    return CurrentPageBookmarkLocked() >= 0;
}

// UTF-8-safe cut to `max_chars` characters, with an ellipsis.
std::string ShortLabel(const std::string& text, size_t max_chars)
{
    size_t chars = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) {
            if (chars == max_chars) {
                std::string cut = text.substr(0, i);
                while (!cut.empty() && cut.back() == ' ') {
                    cut.pop_back();
                }
                return cut + "…";
            }
            ++chars;
        }
    }
    return text;
}

epaper_ui::ReaderPageState BuildLibraryStateLocked()
{
    epaper_ui::ReaderPageState state = {};
    state.mode = epaper_ui::ReaderPageMode::kLibrary;
    state.title_text = "Livres";
    if (s_batch_active) {
        const int n = static_cast<int>(s_batch.size());
        state.title_text = n == 0   ? "Sélection"
                           : n == 1 ? "1 sélectionné"
                                    : std::to_string(n) + " sélectionnés";
    }

    const int rows = epaper_ui::ReaderLibraryVisibleRows(PortraitWidth(), PortraitHeight());
    const int count = static_cast<int>(s_books.size());
    const int focused = FocusedBookLocked();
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
        const book_service::BookEntry& book = s_books[static_cast<size_t>(i)];
        epaper_ui::MenuItemState item = {};
        const int progress = s_progress[static_cast<size_t>(i)];
        item.shows_badge = progress >= 0 && !s_batch_active;
        if (item.shows_badge) {
            item.badge.label_text = progress >= 100 ? "Lu" : std::to_string(progress) + " %";
        }
        state.item_checks.push_back(s_batch_active ? (s_batch.count(book.file_name) ? 1 : 0)
                                                   : -1);
        item.label_text = TruncateToWidth(kLibraryRowRole, book.display_name,
                                          row_width - (item.shows_badge || s_batch_active
                                                           ? kBadgeReserve
                                                           : 0));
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
    } else if (s_books.empty()) {
        state.message_text =
            "Aucun livre pour l'instant.\n"
            "Copiez des fichiers .epub ou .txt dans le dossier « Livres » de la carte SD : "
            "Réglages, Activer l'OTG, puis branchez la carte au PC.";
    }
    return state;
}

epaper_ui::ReaderPageState BuildReadingStateLocked()
{
    epaper_ui::ReaderPageState state = {};
    state.mode = epaper_ui::ReaderPageMode::kReading;
    state.text_size = s_text_size;
    if (s_page_starts.empty()) {
        return state;
    }
    const std::string_view text = s_text.view();
    const epaper_ui::ReaderTextMetrics metrics =
        epaper_ui::ReaderTextMetricsFor(PortraitWidth(), PortraitHeight(), s_text_size);
    std::vector<epaper_ui::ReaderTextLine> lines;
    (void)epaper_ui::LayoutReaderPage(text, s_page_starts[static_cast<size_t>(s_page)], metrics,
                                      &lines);
    state.lines.reserve(lines.size());
    for (const epaper_ui::ReaderTextLine& line : lines) {
        state.lines.push_back({std::string(text.substr(line.start, line.length)), line.indent});
    }

    char page_label[48] = {};
    std::snprintf(page_label, sizeof(page_label), "%s%d / %d",
                  PageHasBookmarkLocked() ? "Marque-page · " : "", s_page + 1,
                  static_cast<int>(s_page_starts.size()));
    state.page_label = page_label;
    if (s_busy) {
        state.page_label = "Mise en page…";
    }
    if (s_book_index >= 0 && s_book_index < static_cast<int>(s_books.size())) {
        const int room = metrics.width - epaper_ui::MeasureText(kInfoRole, state.page_label) -
                         design::spacing::k16;
        state.book_label = TruncateToWidth(
            kInfoRole, s_books[static_cast<size_t>(s_book_index)].display_name, room);
    }
    return state;
}

epaper_ui::ReaderPageState BuildStateLocked()
{
    return s_mode == Mode::kReading ? BuildReadingStateLocked() : BuildLibraryStateLocked();
}

bool ScreenActive()
{
    return display_service::GetCurrentScreen() == display_service::ScreenId::kReader;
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

// ---- Worker ------------------------------------------------------------------------------

void ShowDeleteConfirm(const std::string& file_name, bool unreadable);

std::vector<uint32_t> Paginate(std::string_view text, epaper_ui::ReaderTextSize size)
{
    const epaper_ui::ReaderTextMetrics metrics =
        epaper_ui::ReaderTextMetricsFor(PortraitWidth(), PortraitHeight(), size);
    std::vector<uint32_t> starts;
    uint32_t pos = 0;
    while (pos < text.size()) {
        starts.push_back(pos);
        const uint32_t next = epaper_ui::LayoutReaderPage(text, pos, metrics, nullptr);
        if (next <= pos) {
            break;
        }
        pos = next;
        if (starts.size() % 16 == 0) {
            vTaskDelay(1);  // let the idle task (and its watchdog) run
        }
    }
    if (starts.empty()) {
        starts.push_back(0);
    }
    return starts;
}

int PageForOffset(const std::vector<uint32_t>& starts, uint32_t offset)
{
    const auto it = std::upper_bound(starts.begin(), starts.end(), offset);
    return std::max(0, static_cast<int>(it - starts.begin()) - 1);
}

void Worker(void* raw_args)
{
    WorkerArgs* args = static_cast<WorkerArgs*>(raw_args);
    const int64_t started_us = esp_timer_get_time();

    book_service::BookText loaded;
    esp_err_t err = ESP_OK;
    std::string_view text;
    if (args->load) {
        err = book_service::LoadBook(args->book, &loaded);
        text = loaded.view();
    } else {
        // Re-pagination: the open text is not touched by anyone while s_busy is set.
        std::lock_guard<std::mutex> lock(s_mutex);
        text = s_text.view();
    }

    std::vector<uint32_t> starts;
    if (err == ESP_OK) {
        starts = Paginate(text, args->text_size);
    }

    bool refresh = false;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (args->generation == s_generation) {
            refresh = true;
            if (err != ESP_OK) {
                ESP_LOGW(kTag, "Cannot open \"%s\": %s", args->book.display_name.c_str(),
                         esp_err_to_name(err));
                s_mode = Mode::kLibrary;
                s_book_index = -1;
                s_message = err == ESP_ERR_NO_MEM
                                ? "Ce livre est trop gros pour la mémoire de l'appareil."
                                : "Impossible d'ouvrir ce livre. Il est peut-être protégé "
                                  "(DRM) ou dans un format non pris en charge.";
            } else {
                if (args->load) {
                    s_text = std::move(loaded);
                }
                s_page_starts = std::move(starts);
                s_page = std::min(PageForOffset(s_page_starts, args->resume_offset),
                                  static_cast<int>(s_page_starts.size()) - 1);
                s_mode = Mode::kReading;
                s_busy = false;
                s_message.clear();
                s_turns_since_full = 0;
                ESP_LOGI(kTag, "\"%s\": %u pages, at page %d (%lld ms)",
                         args->book.display_name.c_str(),
                         static_cast<unsigned>(s_page_starts.size()), s_page + 1,
                         static_cast<long long>((esp_timer_get_time() - started_us) / 1000));
            }
        }
    }
    const bool offer_delete = refresh && err != ESP_OK && err != ESP_ERR_INVALID_STATE &&
                              err != ESP_ERR_NO_MEM && args->load;
    const book_service::BookEntry failed_book = args->book;
    delete args;
    if (refresh) {
        RequestRefresh(display_service::RefreshMode::kFull);
    }
    if (offer_delete && ScreenActive()) {
        ShowDeleteConfirm(failed_book.file_name, true);
    }
    s_worker_active.store(false, std::memory_order_release);
    vTaskDelete(nullptr);
}

bool StartWorker(WorkerArgs* args)
{
    bool expected = false;
    if (!s_worker_active.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        delete args;
        return false;
    }
    const BaseType_t created =
        xTaskCreatePinnedToCore(Worker, "reader_load", kWorkerStackBytes, args,
                                followup_task_config::kPriorityStorage, nullptr,
                                followup_task_config::kAppCore);
    if (created != pdPASS) {
        delete args;
        s_worker_active.store(false, std::memory_order_release);
        ESP_LOGW(kTag, "Cannot start the reader worker");
        return false;
    }
    return true;
}

void OpenBook(int index, bool from_start = false)
{
    WorkerArgs* args = new WorkerArgs();
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_worker_active.load() || index < 0 || index >= static_cast<int>(s_books.size())) {
            delete args;
            return;
        }
        LoadTextSizeLocked();
        const book_service::BookEntry& book = s_books[static_cast<size_t>(index)];
        args->generation = ++s_generation;
        args->load = true;
        args->book = book;
        args->resume_offset =
            from_start ? 0 : ReadU32(BookKey('o', book.file_name).c_str(), 0);
        args->text_size = s_text_size;
        s_mode = Mode::kLoading;
        s_book_index = index;
        s_bookmarks = LoadBookmarks(book.file_name);
        s_message = "Ouverture de « " + book.display_name + " »…";
        s_text.Reset();
        s_page_starts.clear();
    }
    RequestRefresh(display_service::RefreshMode::kPartial);
    if (!StartWorker(args)) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_mode = Mode::kLibrary;
        s_message = "Impossible d'ouvrir le livre (mémoire insuffisante).";
    }
}

void CloseBookLocked()
{
    SaveBookmarkLocked();
    s_mode = Mode::kLibrary;
    s_text.Reset();
    s_page_starts.clear();
    s_page = 0;
    s_message.clear();
    ++s_generation;
}

int BookIndexByNameLocked(const std::string& file_name)
{
    for (size_t i = 0; i < s_books.size(); ++i) {
        if (s_books[i].file_name == file_name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// Asks before deleting a book. `unreadable` adapts the title after a failed opening.
void ShowDeleteConfirm(const std::string& file_name, bool unreadable)
{
    epaper_ui::SelectModalState modal = {};
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_delete_index = BookIndexByNameLocked(file_name);
        if (s_delete_index < 0) {
            return;
        }
        modal.title_text = unreadable ? "Livre illisible : le supprimer ?" : "Supprimer ce livre ?";
        modal.items.push_back({"Non, le garder"});
        modal.items.push_back({"Oui, le supprimer"});
        modal.selected_index = 0;
        s_menu_kind = MenuKind::kConfirmDelete;
    }
    if (overlay_runtime::ShowSelectModal(modal) != ESP_OK) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_menu_kind = MenuKind::kNone;
    }
}

void EraseBookmark(const std::string& file_name)
{
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &handle) == ESP_OK) {
        (void)nvs_erase_key(handle, BookKey('o', file_name).c_str());
        (void)nvs_erase_key(handle, BookKey('p', file_name).c_str());
        (void)nvs_erase_key(handle, BookKey('m', file_name).c_str());
        (void)nvs_commit(handle);
        nvs_close(handle);
    }
}

void ApplyLibraryChange()
{
    footer_runtime::SetProjectionState(BuildFooterProjectionState());
    (void)footer_runtime::UpdateDisplayState();
    RequestRefresh(display_service::RefreshMode::kFull);
}

// Deletes the book files and their bookmarks, then shows the library again.
void DeleteBooks(const std::vector<std::string>& file_names)
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_worker_active.load()) {
            return;
        }
        int deleted = 0;
        int failed = 0;
        std::string last_name;
        for (const std::string& file_name : file_names) {
            const int index = BookIndexByNameLocked(file_name);
            if (index < 0) {
                continue;
            }
            const book_service::BookEntry book = s_books[static_cast<size_t>(index)];
            if (s_mode == Mode::kReading && s_book_index == index) {
                s_mode = Mode::kLibrary;  // do not save a bookmark for a book being deleted
                s_text.Reset();
                s_page_starts.clear();
                s_page = 0;
                ++s_generation;
            }
            if (book_service::DeleteBook(book) == ESP_OK) {
                EraseBookmark(book.file_name);
                ++deleted;
                last_name = book.display_name;
            } else {
                ++failed;
            }
        }
        s_book_index = -1;
        s_batch_active = false;
        s_batch.clear();
        ReloadLibraryLocked();
        if (failed > 0) {
            s_message = "Impossible de supprimer certains livres.";
        } else if (deleted == 1) {
            s_message = "« " + last_name + " » a été supprimé.";
        } else if (deleted > 1) {
            s_message = std::to_string(deleted) + " livres ont été supprimés.";
        }
    }
    ApplyLibraryChange();
}

void DeleteBookAt(int index)
{
    std::string file_name;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (index < 0 || index >= static_cast<int>(s_books.size())) {
            return;
        }
        file_name = s_books[static_cast<size_t>(index)].file_name;
    }
    DeleteBooks({file_name});
}

void ShowBookMenu(int index)
{
    epaper_ui::SelectModalState modal = {};
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (index < 0 || index >= static_cast<int>(s_books.size())) {
            return;
        }
        const int progress = s_progress[static_cast<size_t>(index)];
        s_book_menu_index = index;
        s_book_actions.clear();
        modal.title_text = TruncateToWidth(design::TypographyRole::kLabelMediumBlack,
                                           s_books[static_cast<size_t>(index)].display_name,
                                           PortraitWidth() - 96);
        modal.items.push_back({progress > 0 && progress < 100 ? "Reprendre" : "Lire"});
        s_book_actions.push_back(BookAction::kResume);
        if (progress > 0) {
            modal.items.push_back({"Reprendre depuis le début"});
            s_book_actions.push_back(BookAction::kFromStart);
        }
        modal.items.push_back({progress >= 100 ? "Marquer comme non lu" : "Marquer comme lu"});
        s_book_actions.push_back(BookAction::kToggleRead);
        modal.items.push_back({"Supprimer"});
        s_book_actions.push_back(BookAction::kDelete);
        modal.items.push_back({"Sélectionner plusieurs"});
        s_book_actions.push_back(BookAction::kSelectMany);
        modal.items.push_back({"Fermer"});
        s_book_actions.push_back(BookAction::kClose);
        modal.selected_index = 0;
        s_menu_kind = MenuKind::kBook;
    }
    if (overlay_runtime::ShowSelectModal(modal) != ESP_OK) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_menu_kind = MenuKind::kNone;
    }
}

void ShowBatchMenu()
{
    epaper_ui::SelectModalState modal = {};
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        const int n = static_cast<int>(s_batch.size());
        modal.title_text = n == 0   ? "Sélection"
                           : n == 1 ? "1 livre sélectionné"
                                    : std::to_string(n) + " livres sélectionnés";
        if (n > 0) {
            modal.items.push_back({"Supprimer"});
        }
        modal.items.push_back({"Tout sélectionner"});
        modal.items.push_back({"Tout désélectionner"});
        modal.items.push_back({"Quitter la sélection"});
        modal.selected_index = 0;
        s_menu_kind = MenuKind::kBatch;
    }
    if (overlay_runtime::ShowSelectModal(modal) != ESP_OK) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_menu_kind = MenuKind::kNone;
    }
}

// Marks a book as read (100 %) or not read (bookmark forgotten).
void SetBookRead(int index, bool read)
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (index < 0 || index >= static_cast<int>(s_books.size())) {
            return;
        }
        const std::string& name = s_books[static_cast<size_t>(index)].file_name;
        if (read) {
            WriteU32Pairs({{BookKey('p', name), 100U}});
            s_progress[static_cast<size_t>(index)] = 100;
        } else {
            EraseBookmark(name);
            s_progress[static_cast<size_t>(index)] = -1;
        }
    }
    RequestRefresh(display_service::RefreshMode::kPartial);
}

void HandleBookMenu(int selected_index)
{
    BookAction action = BookAction::kClose;
    int index = -1;
    int progress = -1;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (selected_index < 0 || selected_index >= static_cast<int>(s_book_actions.size()) ||
            s_book_menu_index < 0 || s_book_menu_index >= static_cast<int>(s_books.size()) ||
            s_mode != Mode::kLibrary) {
            return;
        }
        action = s_book_actions[static_cast<size_t>(selected_index)];
        index = s_book_menu_index;
        progress = s_progress[static_cast<size_t>(index)];
    }
    switch (action) {
        case BookAction::kResume:
            OpenBook(index);
            break;
        case BookAction::kFromStart:
            OpenBook(index, true);
            break;
        case BookAction::kToggleRead:
            SetBookRead(index, progress < 100);
            break;
        case BookAction::kDelete: {
            std::string name;
            {
                std::lock_guard<std::mutex> lock(s_mutex);
                name = s_books[static_cast<size_t>(index)].file_name;
            }
            ShowDeleteConfirm(name, false);
            break;
        }
        case BookAction::kSelectMany: {
            {
                std::lock_guard<std::mutex> lock(s_mutex);
                s_batch_active = true;
                s_batch.clear();
                s_batch.insert(s_books[static_cast<size_t>(index)].file_name);
                s_message.clear();
            }
            RequestRefresh(display_service::RefreshMode::kPartial);
            break;
        }
        case BookAction::kClose:
        default:
            break;
    }
}

void HandleBatchMenu(int selected_index)
{
    int count = 0;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        count = static_cast<int>(s_batch.size());
    }
    if (selected_index < 0) {
        return;  // closed without a choice
    }
    // Rows: [Supprimer], Tout sélectionner, Tout désélectionner, Quitter la sélection.
    const int row = count > 0 ? selected_index : selected_index + 1;
    switch (row) {
        case 0: {
            epaper_ui::SelectModalState modal = {};
            modal.title_text = count == 1 ? "Supprimer 1 livre ?"
                                          : "Supprimer " + std::to_string(count) + " livres ?";
            modal.items.push_back({"Non, les garder"});
            modal.items.push_back({"Oui, supprimer"});
            modal.selected_index = 0;
            {
                std::lock_guard<std::mutex> lock(s_mutex);
                s_menu_kind = MenuKind::kConfirmBatchDelete;
            }
            if (overlay_runtime::ShowSelectModal(modal) != ESP_OK) {
                std::lock_guard<std::mutex> lock(s_mutex);
                s_menu_kind = MenuKind::kNone;
            }
            return;
        }
        case 1: {
            std::lock_guard<std::mutex> lock(s_mutex);
            for (const book_service::BookEntry& book : s_books) {
                s_batch.insert(book.file_name);
            }
            break;
        }
        case 2: {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_batch.clear();
            break;
        }
        default: {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_batch_active = false;
            s_batch.clear();
            break;
        }
    }
    RequestRefresh(display_service::RefreshMode::kPartial);
}

void ShowMenu()
{
    epaper_ui::SelectModalState modal = {};
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        modal.title_text = "Lecture";
        s_menu_actions.clear();
        if (!s_text.chapters.empty()) {
            modal.items.push_back({"Chapitres"});
            s_menu_actions.push_back(MenuAction::kChapters);
        }
        modal.items.push_back(
            {PageHasBookmarkLocked() ? "Retirer le marque-page" : "Marquer cette page"});
        s_menu_actions.push_back(MenuAction::kBookmarkToggle);
        if (!s_bookmarks.empty()) {
            modal.items.push_back({"Marque-pages (" + std::to_string(s_bookmarks.size()) + ")"});
            s_menu_actions.push_back(MenuAction::kBookmarks);
        }
        modal.items.push_back({"Taille du texte"});
        s_menu_actions.push_back(MenuAction::kTextSize);
        modal.items.push_back({"Revenir au début"});
        s_menu_actions.push_back(MenuAction::kStart);
        modal.items.push_back({"Bibliothèque"});
        s_menu_actions.push_back(MenuAction::kLibrary);
        modal.items.push_back({"Supprimer ce livre"});
        s_menu_actions.push_back(MenuAction::kDelete);
        modal.items.push_back({"Fermer"});
        s_menu_actions.push_back(MenuAction::kClose);
        modal.selected_index = 0;
        s_menu_kind = MenuKind::kReading;
    }
    if (overlay_runtime::ShowSelectModal(modal) != ESP_OK) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_menu_kind = MenuKind::kNone;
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
    return display_service::SetReaderPageState(state);
}

esp_err_t UpdateDisplayStateAndRequestRefresh(const display_service::RefreshRequest& refresh_request)
{
    return ui_refresh_runtime::Schedule(ui_refresh_runtime::SurfaceKey::kReaderPage,
                                        &UpdateDisplayState, refresh_request);
}

void ResetFocus()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    LoadTextSizeLocked();
    if (s_mode == Mode::kLibrary) {
        s_message.clear();
        ReloadLibraryLocked();
    }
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
        if (s_mode == Mode::kLoading || s_busy) {
            outcome.handled = true;  // ignore input until the book is ready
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

        // Reading: UP = previous page, DOWN = next page.
        const int last_page = static_cast<int>(s_page_starts.size()) - 1;
        const int target = std::clamp(s_page + (delta > 0 ? 1 : -1), 0, std::max(0, last_page));
        outcome.handled = true;
        if (target == s_page) {
            return outcome;
        }
        outcome.play_navigation_cue = true;
        s_page = target;
        if (++s_turns_since_full >= kFullRefreshEvery) {
            s_turns_since_full = 0;
            refresh_mode = display_service::RefreshMode::kFull;
        }
        if (++s_turns_since_save >= kSaveEvery || s_page == last_page) {
            SaveBookmarkLocked();
        }
    }
    RequestRefresh(refresh_mode);
    return outcome;
}

ActivateResult ActivateFocusedItem()
{
    Mode mode = Mode::kLibrary;
    int book = -1;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        mode = s_mode;
        if (mode == Mode::kLoading || s_busy) {
            return {ActivateIntent::kHandled, true, false};
        }
        if (mode == Mode::kLibrary) {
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
            book = FocusedBookLocked();
            if (book < 0) {
                return {};  // e.g. the Sticky footer button: handled centrally
            }
            if (s_batch_active) {
                const std::string& name = s_books[static_cast<size_t>(book)].file_name;
                if (s_batch.erase(name) == 0) {
                    s_batch.insert(name);
                }
                mode = Mode::kLoading;  // marker: toggled, just repaint
            }
        }
    }
    if (mode == Mode::kReading) {
        ShowMenu();
    } else if (mode == Mode::kLoading) {
        RequestRefresh(display_service::RefreshMode::kPartial);
    } else {
        OpenBook(book);
    }
    return {ActivateIntent::kHandled, true, true};
}

footer_runtime::ProjectionState BuildFooterProjectionState()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return BuildFooterProjectionStateLocked();
}

bool ExitActiveControl()
{
    bool exit_batch = false;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode == Mode::kLoading || s_busy) {
            return true;  // swallow: the worker owns the book right now
        }
        if (s_mode == Mode::kLibrary && s_batch_active) {
            s_batch_active = false;
            s_batch.clear();
            exit_batch = true;
        } else if (s_mode != Mode::kReading) {
            return false;
        } else {
            CloseBookLocked();
            ReloadLibraryLocked();
        }
    }
    if (exit_batch) {
        RequestRefresh(display_service::RefreshMode::kPartial);
        return true;
    }
    footer_runtime::SetProjectionState(BuildFooterProjectionState());
    (void)footer_runtime::UpdateDisplayState();
    RequestRefresh(display_service::RefreshMode::kFull);
    return true;
}

bool IsReading()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_mode != Mode::kLibrary;
}

static void ShowListMenu(MenuKind kind)
{
    epaper_ui::SelectModalState modal = {};
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode != Mode::kReading || s_page_starts.empty()) {
            return;
        }
        const uint32_t here = s_page_starts[static_cast<size_t>(s_page)];
        if (kind == MenuKind::kTextSizes) {
            modal.title_text = "Taille du texte";
            for (size_t i = 0; i < std::size(kSizeChoices); ++i) {
                modal.items.push_back({kSizeChoices[i].label});
                if (kSizeChoices[i].size == s_text_size) {
                    modal.selected_index = static_cast<int>(i);
                }
            }
        } else if (kind == MenuKind::kChapters) {
            modal.title_text = "Chapitres";
            const auto [start, end] = CurrentPageRangeLocked();
            for (size_t i = 0; i < s_text.chapters.size(); ++i) {
                const book_service::BookChapter& chapter = s_text.chapters[i];
                modal.items.push_back({ShortLabel(chapter.title, kMenuLabelChars)});
                if (chapter.offset < end) {
                    modal.selected_index = static_cast<int>(i);  // the chapter being read
                }
            }
        } else if (kind == MenuKind::kBookmarks || kind == MenuKind::kDeleteBookmark) {
            const bool deleting = kind == MenuKind::kDeleteBookmark;
            modal.title_text = deleting ? "Supprimer lequel ?" : "Marque-pages";
            for (size_t i = 0; i < s_bookmarks.size(); ++i) {
                const auto it = std::upper_bound(s_page_starts.begin(), s_page_starts.end(),
                                                 s_bookmarks[i]);
                const int page = std::max(1, static_cast<int>(it - s_page_starts.begin()));
                // Page number, then the start of the page's text.
                const std::string_view text = s_text.view();
                size_t pos = std::min<size_t>(s_bookmarks[i], text.size());
                while (pos < text.size() && text[pos] == '\n') {
                    ++pos;
                }
                const size_t stop = text.find('\n', pos);
                std::string excerpt(text.substr(
                    pos, std::min<size_t>(120, (stop == std::string_view::npos ? text.size() : stop) - pos)));
                modal.items.push_back({ShortLabel("p. " + std::to_string(page) + " · " + excerpt,
                                                  kMenuLabelChars)});
                if (s_bookmarks[i] <= here) {
                    modal.selected_index = static_cast<int>(i);
                }
            }
            if (!s_bookmarks.empty()) {
                modal.items.push_back({deleting ? "Tout supprimer" : "Supprimer un marque-page"});
            }
        }
        if (modal.items.empty()) {
            return;
        }
        s_menu_kind = kind;
    }
    if (overlay_runtime::ShowSelectModal(modal) != ESP_OK) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_menu_kind = MenuKind::kNone;
    }
}

// Shows the page holding `offset` (section breaks at the offset skipped).
static void JumpToOffsetLocked(uint32_t offset)
{
    const std::string_view text = s_text.view();
    while (offset < text.size() && text[offset] == '\n') {
        ++offset;
    }
    s_page = std::min(PageForOffset(s_page_starts, offset),
                      static_cast<int>(s_page_starts.size()) - 1);
    s_turns_since_full = 0;
    SaveBookmarkLocked();
}

static void ChangeTextSize(epaper_ui::ReaderTextSize size)
{
    WorkerArgs* args = new WorkerArgs();
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode != Mode::kReading || s_busy || size == s_text_size || s_page_starts.empty()) {
            delete args;
            return;
        }
        s_text_size = size;
        WriteU32Pairs({{kTextSizeKey, static_cast<uint32_t>(s_text_size)}});
        args->generation = ++s_generation;
        args->load = false;
        args->book = s_books[static_cast<size_t>(s_book_index)];
        args->resume_offset = s_page_starts[static_cast<size_t>(s_page)];
        args->text_size = s_text_size;
        s_busy = true;
    }
    if (!StartWorker(args)) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_busy = false;
    }
    RequestRefresh(display_service::RefreshMode::kPartial);
}

// Answer to the text size / chapters / bookmarks lists.
static void HandleListMenu(MenuKind kind, int selected_index)
{
    if (selected_index < 0) {
        return;
    }
    if (kind == MenuKind::kTextSizes) {
        if (selected_index < static_cast<int>(std::size(kSizeChoices))) {
            ChangeTextSize(kSizeChoices[selected_index].size);
        }
        return;
    }
    if (kind == MenuKind::kBookmarks) {
        bool delete_row = false;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            delete_row = selected_index == static_cast<int>(s_bookmarks.size());
        }
        if (delete_row) {
            ShowListMenu(MenuKind::kDeleteBookmark);
            return;
        }
    }
    if (kind == MenuKind::kDeleteBookmark) {
        bool more_left = false;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (selected_index == static_cast<int>(s_bookmarks.size())) {
                s_bookmarks.clear();  // "Tout supprimer"
            } else if (selected_index < static_cast<int>(s_bookmarks.size())) {
                s_bookmarks.erase(s_bookmarks.begin() + selected_index);
            } else {
                return;
            }
            SaveBookmarksLocked();
            more_left = !s_bookmarks.empty();
        }
        RequestRefresh(display_service::RefreshMode::kPartial);  // "Marque-page" label
        if (more_left) {
            ShowListMenu(MenuKind::kDeleteBookmark);  // delete another one, BOOT to stop
        }
        return;
    }
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode != Mode::kReading || s_busy || s_page_starts.empty()) {
            return;
        }
        if (kind == MenuKind::kChapters) {
            if (selected_index >= static_cast<int>(s_text.chapters.size())) {
                return;
            }
            JumpToOffsetLocked(s_text.chapters[static_cast<size_t>(selected_index)].offset);
        } else {
            if (selected_index >= static_cast<int>(s_bookmarks.size())) {
                return;
            }
            JumpToOffsetLocked(s_bookmarks[static_cast<size_t>(selected_index)]);
        }
    }
    RequestRefresh(display_service::RefreshMode::kFull);
}

bool HandleMenuSelection(int selected_index)
{
    MenuAction action = MenuAction::kClose;
    int delete_index = -1;
    MenuKind pending_kind = MenuKind::kNone;
    std::vector<std::string> batch_names;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        const MenuKind kind = s_menu_kind;
        s_menu_kind = MenuKind::kNone;
        if (kind == MenuKind::kNone) {
            return false;
        }
        if (kind == MenuKind::kBook || kind == MenuKind::kBatch ||
            kind == MenuKind::kTextSizes || kind == MenuKind::kChapters ||
            kind == MenuKind::kBookmarks || kind == MenuKind::kDeleteBookmark) {
            pending_kind = kind;
        } else if (kind == MenuKind::kConfirmBatchDelete) {
            if (selected_index == 1) {
                batch_names.assign(s_batch.begin(), s_batch.end());
            }
            pending_kind = kind;
        }
        if (kind == MenuKind::kConfirmDelete) {
            if (selected_index != 1) {
                return true;  // "keep"
            }
            delete_index = s_delete_index;
        }
    }
    if (pending_kind == MenuKind::kBook) {
        HandleBookMenu(selected_index);
        return true;
    }
    if (pending_kind == MenuKind::kBatch) {
        HandleBatchMenu(selected_index);
        return true;
    }
    if (pending_kind == MenuKind::kTextSizes || pending_kind == MenuKind::kChapters ||
        pending_kind == MenuKind::kBookmarks || pending_kind == MenuKind::kDeleteBookmark) {
        HandleListMenu(pending_kind, selected_index);
        return true;
    }
    if (pending_kind == MenuKind::kConfirmBatchDelete) {
        if (!batch_names.empty()) {
            DeleteBooks(batch_names);
        }
        return true;
    }
    if (delete_index >= 0) {
        DeleteBookAt(delete_index);
        return true;
    }
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (selected_index < 0 || selected_index >= static_cast<int>(s_menu_actions.size()) ||
            s_mode != Mode::kReading) {
            return true;
        }
        action = s_menu_actions[static_cast<size_t>(selected_index)];
    }

    switch (action) {
        case MenuAction::kTextSize:
            ShowListMenu(MenuKind::kTextSizes);
            break;
        case MenuAction::kChapters:
            ShowListMenu(MenuKind::kChapters);
            break;
        case MenuAction::kBookmarks:
            ShowListMenu(MenuKind::kBookmarks);
            break;
        case MenuAction::kBookmarkToggle: {
            {
                std::lock_guard<std::mutex> lock(s_mutex);
                if (s_page_starts.empty()) {
                    break;
                }
                const int existing = CurrentPageBookmarkLocked();
                if (existing >= 0) {
                    s_bookmarks.erase(s_bookmarks.begin() + existing);
                } else {
                    if (s_bookmarks.size() >= kMaxBookmarks) {
                        s_bookmarks.erase(s_bookmarks.begin());  // drop the oldest position
                    }
                    s_bookmarks.push_back(s_page_starts[static_cast<size_t>(s_page)]);
                    std::sort(s_bookmarks.begin(), s_bookmarks.end());
                }
                SaveBookmarksLocked();
            }
            RequestRefresh(display_service::RefreshMode::kPartial);
            break;
        }
        case MenuAction::kStart: {
            {
                std::lock_guard<std::mutex> lock(s_mutex);
                s_page = 0;
                s_turns_since_full = 0;
                SaveBookmarkLocked();
            }
            RequestRefresh(display_service::RefreshMode::kFull);
            break;
        }
        case MenuAction::kLibrary:
            (void)ExitActiveControl();
            break;
        case MenuAction::kDelete: {
            std::string file_name;
            {
                std::lock_guard<std::mutex> lock(s_mutex);
                if (s_book_index >= 0 && s_book_index < static_cast<int>(s_books.size())) {
                    file_name = s_books[static_cast<size_t>(s_book_index)].file_name;
                }
            }
            if (!file_name.empty()) {
                ShowDeleteConfirm(file_name, false);
            }
            break;
        }
        case MenuAction::kClose:
        default:
            break;
    }
    return true;
}

bool ShowLongPressMenu()
{
    int book = -1;
    bool batch = false;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_mode == Mode::kLoading || s_busy) {
            return false;
        }
        if (s_mode == Mode::kReading) {
            book = -2;
        } else {
            batch = s_batch_active;
            book = FocusedBookLocked();
        }
    }
    if (book == -2) {
        ShowMenu();
        return true;
    }
    if (batch) {
        ShowBatchMenu();
        return true;
    }
    if (book >= 0) {
        ShowBookMenu(book);
        return true;
    }
    return false;
}

void ForgetMenu()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    s_menu_kind = MenuKind::kNone;
}

}  // namespace reader_page_runtime
