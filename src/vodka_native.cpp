// Training Rate - VODKA native mod (.asi) for GTA VI 1.0.2.1 (Xbox Series build).
//
// This build does NOT need VISE. It is a ViceHook mod:
//   D:\vodka\mods\  ViceHook.dll  TrainingRate.asi  TrainingRate.ini
// VODKA's native mod loader loads ViceHook.dll and leaves the .asi files beside
// it to ViceHook, which calls scriptRegister() from DllMain. The script then
// runs as a cooperative fiber on the game's script thread (WAIT(0)).
//
// How the multiplier works
// ------------------------
// The story's training scripts (gym, fishing, workouts, ...) read a 24-byte
// FITNESS row for the current skill and level through
// PLAYER::_GET_PLAYER_FITNESS_LEVEL_ENTRY (0x04500C70). Field +0x08 of that row
// is the progress threshold for one level:
//   Strength (type 1), Cardio (type 0), Focus (type 3).
// The scripts compute the on-screen percentage as gain*100/threshold and raise
// the skill when accumulated points reach the same threshold. The row is read
// again every time progress is awarded, so dividing that threshold by the
// configured rate immediately multiplies the progress gain, the percentage
// popup and the level-up speed. The game itself still owns the points, level
// changes, ability rewards and save data.
//
// The rows live in a runtime hash map referenced by the image global at RVA
// 0x09E24FD8 (map+0x28 buckets, map+0x30 bucket pointer; buckets are 0x710 bytes
// with sixteen 0x70-byte key slots; each slot has four {count,pointer} level
// tables, and the game's switch maps type 0 to +0x0C/+0x10, type 2 to
// +0x1C/+0x20, type 1 to +0x2C/+0x30 and type 3 to +0x3C/+0x40). This was read
// from game_scarlett_master.exe 1.0.2.1
// (the lookup at RVA 0x02B311A0 called by the native above). Only field +0x08 of
// the level rows is changed, and only while a multiplier is above 1.
//
// Optional no-decay (v1.2.0, [features] no_decay = true)
// ----------------------------------------------------
// Strength/Cardio are the only Fitness stats that regress: when a workout
// window expires, the game's gamemodes script (f_255C96) zeroes points,
// subtracts a completed workout, and can even drop a level and its health /
// stamina reward. Focus has no decay. With no_decay on, this mod defers the
// due dates of the game's own window-close timers (timer types 1 Strength,
// 0 Cardio) and the Strength unfinished-workout timer (type 5). The timers
// remain present, so the game's rest/window state machine keeps working and
// training still raises the stats, but the loss branches never fire. A
// last-good-state guard additionally puts back any completed workout the
// high-level window-closing branch caps (3 -> 2). Turning no_decay back off
// restores the original timer dates.
//
// Single-player / offline only. Layout constants come from public 1.0.2.1
// research in Kerosene (ACDevkit, MIT) and VISE (letilav0, MIT); the fitness
// table walk, threshold scaling and no-decay guard are new code in this repository.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "main.h"          // ViceHook SDK (vendor/vicehook/inc/main.h)
#include "nativecaller.h"  // vh::invoke (player-switch / fade gating)

#include "training_core.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

using namespace training_rate;

constexpr const char* kModVersion = "1.2.2";
constexpr const wchar_t* kConfigFileName = L"TrainingRate.ini";
constexpr std::uint32_t kGameBuildStamp = 0x6AF783D4u; // Xbox Series 1.0.2.1 PE timestamp
constexpr std::uint64_t kConfigCheckMs = 1000;
constexpr std::uint64_t kTableScanMs = 500;

// GTA VI 1.0.2.1 FITNESS table hash map (see the header comment).
constexpr std::uintptr_t kFitnessMapRva = 0x09E24FD8u;
constexpr std::uintptr_t kFitnessMapBucketCountOffset = 0x28u;
constexpr std::uintptr_t kFitnessMapBucketsOffset = 0x30u;
constexpr std::size_t kFitnessBucketSize = 0x710u;
constexpr std::size_t kFitnessBucketSlots = 16u;
constexpr std::size_t kFitnessSlotSize = 0x70u;
constexpr std::size_t kFitnessRowSize = 0x18u;
constexpr std::size_t kFitnessThresholdOffset = 0x08u;
constexpr std::uint32_t kMaxFitnessBuckets = 0x40000u;
constexpr std::uint32_t kMaxFitnessLevels = 64u;

// Verified GTA VI 1.0.2.1 native ids (same ones the v1.0.x scanner build used).
constexpr std::uint64_t kHashIsPlayerSwitchInProgress = 0xAD6886E212DF34E0ull; // STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS
constexpr std::uint64_t kHashIsScreenFadedOut = 0x20D007B80AB8D37Full;        // CAMERA::IS_SCREEN_FADED_OUT

// Per-character training data (ScriptCharacterPhysique object, +0x58..+0x70).
// The story scripts use arg0.f50.f58 (Strength), .f60 (Cardio), .f68 (Focus)
// and .f70 (scheduled workout-window/incomplete-workout timers). Each of those
// fields is a pointer to a small "holder" object: +0x08 = managed array,
// +0x10 = live element count. A managed array has its length at +0x08, element
// size at +0x10, and element data at +0x28 (the script VM array handlers were
// read from 1.0.2.1; every entry used here is 8 bytes).
constexpr std::uintptr_t kPhysiqueTimerHolderOffset = 0x70u;
constexpr std::uintptr_t kArrayHolderRefOffset = 0x08u;
constexpr std::uintptr_t kArrayHolderCountOffset = 0x10u;
constexpr std::uintptr_t kArrayLengthOffset = 0x08u;
constexpr std::uintptr_t kArrayElementSizeOffset = 0x10u;
constexpr std::uintptr_t kArrayDataOffset = 0x28u;
constexpr std::uint32_t kMaxTimerEntries = 256u;

// The game's own strength/cardio "gains lost" timers. Dates are a 32-bit
// in-game clock value compared with a signed (current > due) check. While a
// guarded timer is active the game itself adds the elapsed game time to its
// date in f_255C96 (shared::func_BCB4B), so the deferred date must leave
// headroom or the addition would wrap around and immediately look overdue.
// We move it ~15.9 years forward but never above INT32_MAX - 200,000,000;
// once it nears the top again, re-base it to the stored deferred date.
constexpr std::int32_t kTimerDeferOffset = 500000000;
constexpr std::int32_t kTimerDeferReserve = 200000000;
constexpr std::int32_t kTimerDeferCeiling = INT32_MAX - kTimerDeferReserve; // 1947483647
constexpr std::int32_t kTimerRebaseThreshold = INT32_MAX - 50000000;       // 2097483647
constexpr int kGuardedTimerTypeCount = 3;
constexpr std::int32_t kGuardedTimerTypes[kGuardedTimerTypeCount] = {
    1, // Strength: window elapsed -> points = 0, workouts--, possibly level--
    0, // Cardio:   window elapsed -> points = 0, workouts--, possibly level--
    5, // Strength: incomplete workout -> points = 0
};

constexpr const char* kDefaultConfig =
    "; TrainingRate.ini - GTA VI 1.0.2.1 训练属性倍率 / training progress multipliers\r\n"
    ";\r\n"
    "; 1.0 = 游戏原版 / the game's normal gain. 2.0 = 两倍 / twice the progress.\r\n"
    "; 例如原本 +10% 的跑步，stamina=2.0 时变成 +20% / e.g. +10% Cardio becomes +20%.\r\n"
    "; 范围 / Range: 1.0 .. 20.0 (低于 1 按 1 / values below 1 count as 1).\r\n"
    "; 改完约 1 秒内自动重读，只影响之后重新计算的进度。\r\n"
    "; Save and it reloads within about a second; only new progress is affected.\r\n"
    ";\r\n"
    "; health  = Strength -> 最大生命值 / maximum health\r\n"
    "; stamina = Cardio   -> 最大体力 / maximum stamina\r\n"
    "; focus   = Focus    -> 战斗专注 / Combat Focus\r\n"
    "; 别名 / Aliases: strength = health, cardio = stamina.\r\n"
    "; 可选分角色覆盖，没写的继承 [rates] / optional per-lead overrides:\r\n"
    "; [jason]\r\n"
    "; health = 2.0\r\n"
    "; [lucia]\r\n"
    "; focus = 2.0\r\n"
    "\r\n"
    "[rates]\r\n"
    "health = 2.0\r\n"
    "stamina = 2.0\r\n"
    "focus = 2.0\r\n"
    "\r\n"
    "[features]\r\n"
    "; no_decay = true: Strength/Cardio 停止训练也不会掉进度、等级或最大生命值/体力；\r\n"
    "; false = 原版锻炼窗口衰退。Focus 在原版不衰退。/ vanilla workout-window decay.\r\n"
    "no_decay = true\r\n";

HMODULE g_module = nullptr;
std::wstring g_config_path;
RateConfig g_rates{};
std::uint64_t g_config_stamp = 0;
bool g_config_present = false;
bool g_config_checked_once = false;
bool g_config_warned = false;
bool g_idle_logged = false;
bool g_build_logged = false;
bool g_image_logged = false;
bool g_map_wait_logged = false;
bool g_map_found_logged = false;
bool g_empty_table_logged = false;
bool g_write_failed_logged = false;
std::uintptr_t g_image_base = 0;

// ---------------------------------------------------------------------------
// No-decay (permanent Strength/Cardio) state
// ---------------------------------------------------------------------------

struct SkillLock {
    bool have = false;
    SkillValue good{}; // last state before the game's inactivity regression
};

struct TimerGuard {
    bool active = false;
    std::int32_t original = 0; // date the game scheduled
    std::int32_t deferred = 0; // date currently written by this mod
};

ArenaScanner g_scanner{};
SkillLock g_locks[kCharacterCount][kSkillCount]{};
TimerGuard g_timer_guards[kCharacterCount][kGuardedTimerTypeCount]{};
bool g_gated = false;
bool g_no_decay_active_logged = false;
bool g_no_decay_wait_logged = false;
bool g_no_decay_layout_logged = false;
bool g_no_decay_restore_failed_logged = false;
bool g_no_decay_timer_write_failed_logged = false;
bool g_no_decay_timer_logged[kCharacterCount]{};
unsigned g_no_decay_defer_log_count = 0;
std::wstring g_timer_state_path;
std::string g_last_saved_timer_state;

// ---------------------------------------------------------------------------
// Logging and file helpers
// ---------------------------------------------------------------------------

void log_format(const char* fmt, ...) noexcept
{
    char buffer[768]{};
    va_list args;
    va_start(args, fmt);
    const int written = std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    if (written > 0)
        logLine(buffer);
}

std::string describe_rates(const RateConfig& config)
{
    char buffer[512]{};
    std::snprintf(buffer, sizeof(buffer), "[rates] health=%.2f stamina=%.2f focus=%.2f", config.global.health,
                  config.global.stamina, config.global.focus);
    std::string out(buffer);
    if (config.jason.has_value()) {
        char more[160]{};
        std::snprintf(more, sizeof(more), " | [jason] health=%.2f stamina=%.2f focus=%.2f", config.jason->health,
                      config.jason->stamina, config.jason->focus);
        out += more;
    }
    if (config.lucia.has_value()) {
        char more[160]{};
        std::snprintf(more, sizeof(more), " | [lucia] health=%.2f stamina=%.2f focus=%.2f", config.lucia->health,
                      config.lucia->stamina, config.lucia->focus);
        out += more;
    }
    out += config.no_decay ? " | [features] no_decay=true" : " | [features] no_decay=false";
    return out;
}

std::wstring module_directory()
{
    wchar_t path[1024]{};
    if (g_module == nullptr)
        return {};
    const DWORD length = GetModuleFileNameW(g_module, path, static_cast<DWORD>(std::size(path)));
    if (length == 0 || length >= std::size(path))
        return {};
    std::wstring result(path, length);
    const std::size_t slash = result.find_last_of(L"\\/");
    if (slash == std::wstring::npos)
        return {};
    result.resize(slash + 1u);
    return result;
}

std::uint64_t file_stamp(const std::wstring& path, bool& exists)
{
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) ||
        (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
        exists = false;
        return 0u;
    }
    exists = true;
    ULARGE_INTEGER time{};
    time.LowPart = data.ftLastWriteTime.dwLowDateTime;
    time.HighPart = data.ftLastWriteTime.dwHighDateTime;
    ULARGE_INTEGER size{};
    size.LowPart = data.nFileSizeLow;
    size.HighPart = data.nFileSizeHigh;
    const std::uint64_t stamp = time.QuadPart ^ (size.QuadPart * 0x9E3779B97F4A7C15ull);
    return stamp == 0u ? 1u : stamp;
}

bool read_text_file(const std::wstring& path, std::string& out)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > 256 * 1024) {
        CloseHandle(file);
        return false;
    }
    out.assign(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD got = 0;
    const bool ok = out.empty() || (ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) != 0 &&
                                    got == out.size());
    CloseHandle(file);
    return ok;
}

bool write_text_file(const std::wstring& path, const std::string& text) noexcept
{
    if (path.empty() || text.size() > 64 * 1024)
        return false;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    const bool ok = text.empty() ||
                    (WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) != 0 &&
                     written == text.size());
    CloseHandle(file);
    return ok;
}

void write_default_config_if_missing()
{
    if (g_config_path.empty())
        return;
    HANDLE file = CreateFileW(g_config_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    DWORD written = 0;
    (void)WriteFile(file, kDefaultConfig, static_cast<DWORD>(std::strlen(kDefaultConfig)), &written, nullptr);
    CloseHandle(file);
    log_format("training-rate: created default config %ls", g_config_path.c_str());
}

void reload_config_if_changed(bool force) noexcept
{
    if (g_config_path.empty())
        return;
    bool exists = false;
    const std::uint64_t stamp = file_stamp(g_config_path, exists);
    if (!exists) {
        if (g_config_present || !g_config_warned) {
            g_config_warned = true;
            logLine("training-rate: TrainingRate.ini is missing; keeping the last rates");
        }
        g_config_present = false;
        g_config_stamp = 0u;
        return;
    }
    if (!force && g_config_checked_once && stamp == g_config_stamp)
        return;
    g_config_checked_once = true;

    std::string text;
    if (!read_text_file(g_config_path, text)) {
        logLine("training-rate: could not read TrainingRate.ini; keeping the last rates");
        return;
    }

    RateConfig parsed{};
    const std::vector<std::string> notes = parse_rate_config(text, parsed);
    g_rates = parsed;
    g_config_stamp = stamp;
    g_config_present = true;
    g_config_warned = false;

    const std::string summary = describe_rates(parsed);
    log_format("training-rate: config loaded %s", summary.c_str());
    const std::size_t shown = std::min<std::size_t>(notes.size(), 8u);
    for (std::size_t i = 0; i < shown; ++i)
        log_format("training-rate: config note: %s", notes[i].c_str());
    if (notes.size() > shown)
        log_format("training-rate: config has %zu more note(s)", notes.size() - shown);
}

// ---------------------------------------------------------------------------
// Memory helpers
// ---------------------------------------------------------------------------

bool read_memory(std::uintptr_t address, void* out, std::size_t size) noexcept
{
    if (address < 0x10000u || out == nullptr || size == 0u)
        return false;
    SIZE_T got = 0u;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), out, size, &got) != 0 &&
           got == size;
}

bool write_memory(std::uintptr_t address, const void* data, std::size_t size) noexcept
{
    if (address < 0x10000u || data == nullptr || size == 0u)
        return false;
    SIZE_T written = 0u;
    if (WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address), data, size, &written) != 0 &&
        written == size)
        return true;
    // The runtime tables are normally heap memory, but allow a temporary
    // read/write window in case this build keeps a row in read-only data.
    DWORD old = 0;
    if (VirtualProtect(reinterpret_cast<void*>(address), size, PAGE_READWRITE, &old) == 0)
        return false;
    const bool ok = WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address), data, size, &written) != 0 &&
                    written == size;
    DWORD restored = 0;
    (void)VirtualProtect(reinterpret_cast<void*>(address), size, old, &restored);
    return ok;
}

bool write_u32(std::uintptr_t address, std::uint32_t value) noexcept
{
    std::uint32_t current = 0;
    if (!read_memory(address, &current, sizeof(current)))
        return false;
    if (current == value)
        return true;
    return write_memory(address, &value, sizeof(value));
}

// ---------------------------------------------------------------------------
// No-decay: the story VM's per-character training timers
// ---------------------------------------------------------------------------
//
// The decompiled 1.0.2.1 gamemodes script updates Strength/Cardio in f_255C96
// when workout-window timer entries fire:
//   type 1 / 0: points = 0, workouts--, and if workouts wraps below zero the
//               level drops by one and the game removes that level's reward;
//   type 3 / 4: the "closing" branch can cap a maxed workout count from 3 to 2;
//   type 5:     the unfinished-workout branch sets Strength points to 0.
// The gain functions (f_2581F3 / f_258A5F) gate further progress on the
// timers still being present. So don't delete them: move the due date far into
// the future. That keeps the window state valid and the player can keep
// training, but the loss branches never fire. If the game does take a workout
// away anyway (the type-3/4 cap, or a race with an already-due timer), put the
// last good record state back.

struct ScriptArrayView {
    std::uintptr_t holder = 0;
    std::uintptr_t array = 0;
    std::uint32_t count = 0;
    std::uint32_t length = 0;
};

struct TimerEntry {
    std::int32_t date = 0;
    std::int32_t type = 0;
};
static_assert(sizeof(TimerEntry) == 8, "timer entry must be {date, type}");

bool query_arena_cb(void* /*ctx*/, ArenaBounds& out) noexcept
{
    if (g_image_base == 0u)
        return false;
    std::uintptr_t base = 0u;
    std::size_t size = 0u;
    if (!read_memory(g_image_base + kArenaBaseRva, &base, sizeof(base)) ||
        !read_memory(g_image_base + kArenaSizeRva, &size, sizeof(size)))
        return false;

    const ArenaBounds bounds{base, size, g_image_base + kMapTypeRva};
    if (!bounds.valid())
        return false;

    // Validate the whole guest-owned range before scanning or writing to it.
    const std::uintptr_t end = base + size;
    std::uintptr_t cursor = base;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION region{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &region, sizeof(region)) == 0u ||
            region.State != MEM_COMMIT || (region.Type != MEM_PRIVATE && region.Type != MEM_MAPPED) ||
            (region.Protect != PAGE_READWRITE && region.Protect != PAGE_WRITECOPY))
            return false;
        const std::uintptr_t next = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
        if (next <= cursor)
            return false;
        cursor = next;
    }
    out = bounds;
    return true;
}

bool read_bytes_cb(void* /*ctx*/, std::uintptr_t address, void* out, std::size_t size) noexcept
{
    return read_memory(address, out, size);
}

bool replace_bytes_cb(void* /*ctx*/, std::uintptr_t address, const void* before, const void* after,
                      std::size_t size) noexcept
{
    if (address < 0x10000u || before == nullptr || after == nullptr || size == 0u || size > sizeof(SkillValue))
        return false;
    unsigned char current[sizeof(SkillValue)]{};
    if (!read_memory(address, current, size) || std::memcmp(before, current, size) != 0)
        return false;
    return write_memory(address, after, size);
}

bool read_script_array(std::uintptr_t holder, ScriptArrayView& out, std::uint32_t max_count) noexcept
{
    out = {};
    if (holder < 0x10000u)
        return false;
    std::uint64_t array = 0;
    std::uint32_t count = 0;
    if (!read_memory(holder + kArrayHolderRefOffset, &array, sizeof(array)) ||
        !read_memory(holder + kArrayHolderCountOffset, &count, sizeof(count)))
        return false;
    if (array < 0x10000u || count > max_count)
        return false;
    const std::uintptr_t array_address = static_cast<std::uintptr_t>(array);
    std::uint32_t length = 0;
    std::uint32_t element_size = 0;
    if (!read_memory(array_address + kArrayLengthOffset, &length, sizeof(length)) ||
        !read_memory(array_address + kArrayElementSizeOffset, &element_size, sizeof(element_size)))
        return false;
    if (element_size != sizeof(TimerEntry) || length < count || length > max_count)
        return false;
    out.holder = holder;
    out.array = array_address;
    out.count = count;
    out.length = length;
    return true;
}

bool read_timers(int who, const ArenaOps& ops, ScriptArrayView& view, std::vector<TimerEntry>& entries) noexcept
{
    entries.clear();
    std::uintptr_t physique = 0u;
    if (!g_scanner.physique_address(who, ops, physique))
        return false;
    std::uint64_t holder = 0;
    if (!read_memory(physique + kPhysiqueTimerHolderOffset, &holder, sizeof(holder)) || holder < 0x10000u)
        return false;
    if (!read_script_array(static_cast<std::uintptr_t>(holder), view, kMaxTimerEntries))
        return false;
    entries.resize(view.count);
    if (view.count == 0u)
        return true;
    return read_memory(view.array + kArrayDataOffset, entries.data(), entries.size() * sizeof(TimerEntry));
}

int guarded_timer_index(std::int32_t type) noexcept
{
    for (int i = 0; i < kGuardedTimerTypeCount; ++i) {
        if (kGuardedTimerTypes[i] == type)
            return i;
    }
    return -1;
}

const char* timer_label(std::int32_t type) noexcept
{
    switch (type) {
    case 0: return "Cardio window close";
    case 1: return "Strength window close";
    case 5: return "Strength incomplete";
    default: return "training timer";
    }
}

std::int32_t defer_timer_date(std::int32_t date) noexcept
{
    if (date <= 0)
        return kTimerDeferCeiling;
    const long long candidate = static_cast<long long>(date) + kTimerDeferOffset;
    if (candidate >= kTimerDeferCeiling)
        return kTimerDeferCeiling;
    return static_cast<std::int32_t>(candidate);
}

void log_timer_list_once(int who, const std::vector<TimerEntry>& entries) noexcept
{
    if (g_no_decay_timer_logged[who])
        return;
    g_no_decay_timer_logged[who] = true;
    std::string list;
    const std::size_t shown = std::min<std::size_t>(entries.size(), 8u);
    for (std::size_t i = 0; i < shown; ++i) {
        if (!list.empty())
            list += ", ";
        char part[64]{};
        std::snprintf(part, sizeof(part), "type=%d date=%d", static_cast<int>(entries[i].type),
                      static_cast<int>(entries[i].date));
        list += part;
    }
    if (entries.size() > shown)
        list += ", ...";
    if (list.empty())
        list = "none";
    log_format("training-rate: no-decay: %s training timers readable (%zu entries: %s)",
               kCharacterNames[who], entries.size(), list.c_str());
}

bool write_timer_date(const ScriptArrayView& view, std::size_t index, std::int32_t date) noexcept
{
    const std::uintptr_t address = view.array + kArrayDataOffset + index * sizeof(TimerEntry);
    std::int32_t current = 0;
    if (!read_memory(address, &current, sizeof(current)))
        return false;
    if (current == date)
        return true;
    return write_memory(address, &date, sizeof(date));
}

bool any_timer_guards_active() noexcept
{
    for (const auto& character : g_timer_guards) {
        for (const auto& guard : character) {
            if (guard.active)
                return true;
        }
    }
    return false;
}

void reset_no_decay_locks() noexcept
{
    for (auto& character : g_locks)
        for (auto& lock : character)
            lock = SkillLock{};
}

void reset_timer_guards() noexcept
{
    for (auto& character : g_timer_guards)
        for (auto& guard : character)
            guard = TimerGuard{};
}

void process_no_decay(int who, const ArenaOps& ops, unsigned ready_mask) noexcept
{
    if ((ready_mask & (1u << who)) == 0u) {
        for (int si = 0; si < kSkillCountNonFocus; ++si)
            g_locks[who][si] = SkillLock{};
        return;
    }

    const char* name = kCharacterNames[static_cast<std::size_t>(who)];

    // 1) Last-good-state guard. Normal completions increase sessions (and reset
    //    points) or increase level, so they never count as a regression here.
    for (int si = 0; si < kSkillCountNonFocus; ++si) {
        const Skill skill = static_cast<Skill>(si);
        SkillValue current{};
        if (!g_scanner.read_skill(who, skill, current, ops)) {
            g_locks[who][si] = SkillLock{};
            continue;
        }
        SkillLock& lock = g_locks[who][si];
        if (lock.have && training_progress_regressed(lock.good, current)) {
            const WriteResult restored = g_scanner.write_skill(who, skill, lock.good, ops);
            if (restored.ok) {
                log_format("training-rate: no-decay: %s %s restored L%d p%d w%d -> L%d p%d w%d",
                           name, kSkillNames[static_cast<std::size_t>(si)], current.level, current.points,
                           current.sessions, lock.good.level, lock.good.points, lock.good.sessions);
                current = lock.good;
            } else if (!g_no_decay_restore_failed_logged) {
                g_no_decay_restore_failed_logged = true;
                logLine("training-rate: no-decay: could not restore a regressed Strength/Cardio state yet (will retry)");
            }
        } else {
            lock.good = current;
        }
        lock.have = true;
    }

    // 2) Defer the timers whose branches would take progress/levels away.
    ScriptArrayView view{};
    std::vector<TimerEntry> entries;
    if (!read_timers(who, ops, view, entries)) {
        if (!g_no_decay_layout_logged) {
            g_no_decay_layout_logged = true;
            std::uintptr_t physique = 0u;
            std::uint64_t holder = 0u;
            std::uint64_t array = 0u;
            std::uint32_t count = 0u;
            std::uint32_t length = 0u;
            std::uint32_t element = 0u;
            (void)g_scanner.physique_address(who, ops, physique);
            if (physique != 0u)
                (void)read_memory(physique + kPhysiqueTimerHolderOffset, &holder, sizeof(holder));
            if (holder >= 0x10000u) {
                (void)read_memory(static_cast<std::uintptr_t>(holder) + kArrayHolderRefOffset, &array, sizeof(array));
                (void)read_memory(static_cast<std::uintptr_t>(holder) + kArrayHolderCountOffset, &count, sizeof(count));
            }
            if (array >= 0x10000u) {
                (void)read_memory(static_cast<std::uintptr_t>(array) + kArrayLengthOffset, &length, sizeof(length));
                (void)read_memory(static_cast<std::uintptr_t>(array) + kArrayElementSizeOffset, &element,
                                  sizeof(element));
            }
            log_format("training-rate: no-decay: %s training timers not readable yet (will retry) "
                       "[physique=0x%llX holder=0x%llX array=0x%llX count=%u length=%u elem=%u]",
                       name, static_cast<unsigned long long>(physique), static_cast<unsigned long long>(holder),
                       static_cast<unsigned long long>(array), static_cast<unsigned>(count),
                       static_cast<unsigned>(length), static_cast<unsigned>(element));
        }
        return;
    }
    log_timer_list_once(who, entries);

    bool present[kGuardedTimerTypeCount]{};
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const TimerEntry entry = entries[i];
        const int gi = guarded_timer_index(entry.type);
        if (gi < 0)
            continue;
        present[gi] = true;
        TimerGuard& guard = g_timer_guards[who][gi];
        if (guard.active) {
            if (entry.date >= guard.deferred) {
                // Still our deferred timer (the game adds elapsed time to it).
                // Only pull it back if that ongoing addition is approaching
                // INT32_MAX, so it can never wrap around to a past date.
                if (entry.date > kTimerRebaseThreshold) {
                    if (write_timer_date(view, i, guard.deferred)) {
                        log_format("training-rate: no-decay: %s %s timer re-based %d -> %d", name,
                                   timer_label(entry.type), entry.date, guard.deferred);
                    } else if (!g_no_decay_timer_write_failed_logged) {
                        g_no_decay_timer_write_failed_logged = true;
                        logLine("training-rate: no-decay: could not re-base a story workout timer yet (will retry)");
                    }
                }
                continue;
            }
            // Below our guarded range means the game scheduled a new normal
            // window. Treat its date as the new original.
            guard.original = entry.date;
            guard.deferred = defer_timer_date(guard.original);
            if (write_timer_date(view, i, guard.deferred)) {
                if (g_no_decay_defer_log_count < 64u) {
                    ++g_no_decay_defer_log_count;
                    log_format("training-rate: no-decay: %s %s timer re-deferred %d -> %d", name,
                               timer_label(entry.type), entry.date, guard.deferred);
                }
            } else if (!g_no_decay_timer_write_failed_logged) {
                g_no_decay_timer_write_failed_logged = true;
                logLine("training-rate: no-decay: could not write a story workout timer yet (will retry)");
            }
            continue;
        }

        guard.original = entry.date;
        guard.deferred = defer_timer_date(guard.original);
        if (write_timer_date(view, i, guard.deferred)) {
            guard.active = true;
            if (g_no_decay_defer_log_count < 64u) {
                ++g_no_decay_defer_log_count;
                log_format("training-rate: no-decay: %s %s timer (type %d) deferred %d -> %d", name,
                           timer_label(entry.type), static_cast<int>(entry.type), entry.date, guard.deferred);
            }
        } else if (!g_no_decay_timer_write_failed_logged) {
            g_no_decay_timer_write_failed_logged = true;
            logLine("training-rate: no-decay: could not write a story workout timer yet (will retry)");
        }
    }

    for (int gi = 0; gi < kGuardedTimerTypeCount; ++gi) {
        if (!present[gi])
            g_timer_guards[who][gi] = TimerGuard{};
    }
}

// Called only after the user turns no_decay back off. Put back the dates the
// game originally scheduled (if the game has not already replaced that timer),
// so the normal decay resumes instead of silently staying disabled forever.
void restore_no_decay_timers(int who, const ArenaOps& ops, unsigned ready_mask) noexcept
{
    if ((ready_mask & (1u << who)) == 0u)
        return;
    ScriptArrayView view{};
    std::vector<TimerEntry> entries;
    if (!read_timers(who, ops, view, entries))
        return;

    bool present[kGuardedTimerTypeCount]{};
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const TimerEntry entry = entries[i];
        const int gi = guarded_timer_index(entry.type);
        if (gi < 0)
            continue;
        present[gi] = true;
        TimerGuard& guard = g_timer_guards[who][gi];
        if (!guard.active)
            continue;
        if (entry.date >= guard.deferred) {
            if (write_timer_date(view, i, guard.original)) {
                guard.active = false;
                log_format("training-rate: no-decay: %s %s timer restored %d -> %d", kCharacterNames[who],
                           timer_label(entry.type), entry.date, guard.original);
            }
        } else {
            // The game replaced the timer itself; we no longer own its date.
            guard.active = false;
        }
    }
    for (int gi = 0; gi < kGuardedTimerTypeCount; ++gi) {
        if (!present[gi])
            g_timer_guards[who][gi] = TimerGuard{};
    }
}

// Persist the original/deferred dates so turning no_decay off after a save and
// reload still restores the game's normal workout-window timers. The file only
// holds {who, timer type, original date, deferred date} for timers this mod
// has moved; it is never required with no_decay left on.
std::string build_timer_guard_state()
{
    std::string text = "# TrainingRate timer guard state v1\n# who type original deferred\n";
    for (int who = 0; who < kCharacterCount; ++who) {
        for (int gi = 0; gi < kGuardedTimerTypeCount; ++gi) {
            const TimerGuard& guard = g_timer_guards[who][gi];
            if (!guard.active)
                continue;
            char line[128]{};
            std::snprintf(line, sizeof(line), "%d %d %d %d\n", who, kGuardedTimerTypes[gi], guard.original,
                          guard.deferred);
            text += line;
        }
    }
    return text;
}

void load_timer_guard_state() noexcept
{
    g_last_saved_timer_state.clear();
    if (g_timer_state_path.empty())
        return;
    std::string text;
    if (!read_text_file(g_timer_state_path, text))
        return;
    g_last_saved_timer_state = text;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t nl = text.find('\n', pos);
        const std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = (nl == std::string::npos) ? text.size() : nl + 1;
        if (line.empty() || line[0] == '#')
            continue;
        unsigned who = 0;
        unsigned type = 0;
        int original = 0;
        int deferred = 0;
        if (sscanf_s(line.c_str(), "%u %u %d %d", &who, &type, &original, &deferred) != 4)
            continue;
        const int gi = guarded_timer_index(static_cast<std::int32_t>(type));
        if (who >= static_cast<unsigned>(kCharacterCount) || gi < 0)
            continue;
        // Reject state left by the old INT32_MAX version (or any malformed
        // line): it would be re-based incorrectly and has no usable headroom.
        // A negative original is allowed: the previous buggy build may have
        // saved an overflowed due date, and the off switch must still put it
        // back (which immediately resumes the overdue game timer).
        if (deferred <= 0 || deferred <= original || deferred > kTimerDeferCeiling)
            continue;
        TimerGuard& guard = g_timer_guards[who][gi];
        guard.active = true;
        guard.original = original;
        guard.deferred = deferred;
    }
}

void commit_timer_guard_state() noexcept
{
    if (g_timer_state_path.empty())
        return;
    if (!g_rates.no_decay && !any_timer_guards_active() && g_last_saved_timer_state.empty())
        return;
    const std::string text = build_timer_guard_state();
    if (text == g_last_saved_timer_state)
        return;
    if (write_text_file(g_timer_state_path, text))
        g_last_saved_timer_state = text;
}

// ---------------------------------------------------------------------------
// FITNESS threshold table
// ---------------------------------------------------------------------------

struct ThresholdEntry {
    std::uintptr_t address = 0; // address of the 24-byte row's threshold field
    std::uint32_t current = 0;
    std::uint32_t key = 0;
    int type = -1;
    std::uint32_t level = 0;
};

struct ThresholdPatch {
    std::uintptr_t address = 0;
    std::uint32_t base = 0;    // value found before this mod changed it
    std::uint32_t applied = 0; // value now in memory (as far as we know)
    std::uint32_t key = 0;
    int skill = -1;
};

struct TableGroup {
    std::uint32_t key = 0;
    int type = -1;
    double rate = 1.0;
    std::vector<std::uint32_t> base;
};

std::vector<ThresholdPatch> g_patches;
std::size_t g_active_patches = 0;
std::string g_last_table_signature;

int character_for_key(std::uint32_t key) noexcept
{
    if (key == kCharacterHashes[0] || key == kScopeHashes[0])
        return 0;
    if (key == kCharacterHashes[1] || key == kScopeHashes[1])
        return 1;
    return -1; // 0 and any other shared/default table use the [rates] block
}

int skill_for_type(int type) noexcept
{
    switch (type) {
    case 1: return static_cast<int>(Skill::Strength); // health
    case 0: return static_cast<int>(Skill::Cardio);   // stamina
    case 3: return static_cast<int>(Skill::Focus);    // focus
    default: return -1;
    }
}

// The game's switch table for the four FITNESS types is not in numeric order:
//   type 0 -> count +0x0C, rows +0x10   (Cardio)
//   type 2 -> count +0x1C, rows +0x20   (not changed)
//   type 1 -> count +0x2C, rows +0x30   (Strength)
//   type 3 -> count +0x3C, rows +0x40   (Focus)
bool descriptor_offsets(int type, std::size_t& count_offset, std::size_t& pointer_offset) noexcept
{
    switch (type) {
    case 0:
        count_offset = 0x0Cu;
        pointer_offset = 0x10u;
        return true;
    case 1:
        count_offset = 0x2Cu;
        pointer_offset = 0x30u;
        return true;
    case 2:
        count_offset = 0x1Cu;
        pointer_offset = 0x20u;
        return true;
    case 3:
        count_offset = 0x3Cu;
        pointer_offset = 0x40u;
        return true;
    default:
        return false;
    }
}

double rate_for_entry(std::uint32_t key, int skill) noexcept
{
    const int who = character_for_key(key);
    if (who >= 0)
        return g_rates.rate_for(who, static_cast<Skill>(skill));
    return g_rates.global.get(static_cast<Skill>(skill));
}

ThresholdPatch* find_patch(std::uintptr_t address) noexcept
{
    for (auto& patch : g_patches) {
        if (patch.address == address)
            return &patch;
    }
    return nullptr;
}

enum class ScanResult { NotReady, Ok, Failed };

// Walk the fitness hash map and return every Strength/Cardio/Focus row.
ScanResult scan_fitness_thresholds(std::vector<ThresholdEntry>& out)
{
    out.clear();
    if (g_image_base == 0u)
        return ScanResult::NotReady;

    std::uint64_t map = 0;
    if (!read_memory(g_image_base + kFitnessMapRva, &map, sizeof(map)))
        return ScanResult::Failed;
    if (map < 0x10000u)
        return ScanResult::NotReady;

    std::uint32_t bucket_count = 0;
    std::uint64_t buckets = 0;
    if (!read_memory(static_cast<std::uintptr_t>(map) + kFitnessMapBucketCountOffset, &bucket_count,
                     sizeof(bucket_count)) ||
        !read_memory(static_cast<std::uintptr_t>(map) + kFitnessMapBucketsOffset, &buckets, sizeof(buckets)))
        return ScanResult::Failed;
    if (bucket_count == 0u || bucket_count > kMaxFitnessBuckets || buckets < 0x10000u)
        return ScanResult::NotReady;

    std::vector<unsigned char> bucket(kFitnessBucketSize);
    for (std::uint32_t bi = 0; bi < bucket_count; ++bi) {
        const std::uintptr_t bucket_address =
            static_cast<std::uintptr_t>(buckets) + static_cast<std::uintptr_t>(bi) * kFitnessBucketSize;
        if (!read_memory(bucket_address, bucket.data(), bucket.size()))
            return ScanResult::Failed;

        for (std::size_t slot = 0; slot < kFitnessBucketSlots; ++slot) {
            const unsigned char tag = bucket[slot];
            if (tag > 0x7Fu)
                continue; // empty tag (the game uses a negative sentinel)
            const unsigned char* entry = bucket.data() + 0x10u + slot * kFitnessSlotSize;
            std::uint32_t key = 0;
            std::memcpy(&key, entry, sizeof(key));
            if ((key & 0x7Fu) != tag)
                continue; // another key with the same low tag bits

            for (const int type : {1, 0, 3}) {
                std::size_t count_offset = 0;
                std::size_t pointer_offset = 0;
                if (!descriptor_offsets(type, count_offset, pointer_offset))
                    continue;
                std::uint32_t count = 0;
                std::uint64_t table = 0;
                std::memcpy(&count, entry + count_offset, sizeof(count));
                std::memcpy(&table, entry + pointer_offset, sizeof(table));
                if (count == 0u || count > kMaxFitnessLevels || table < 0x10000u)
                    continue;

                for (std::uint32_t level = 0; level < count; ++level) {
                    const std::uintptr_t row =
                        static_cast<std::uintptr_t>(table) + static_cast<std::uintptr_t>(level) * kFitnessRowSize;
                    std::uint32_t threshold = 0;
                    if (!read_memory(row + kFitnessThresholdOffset, &threshold, sizeof(threshold)))
                        return ScanResult::Failed;
                    if (threshold == 0u || threshold > 100000000u)
                        continue;
                    out.push_back(ThresholdEntry{row + kFitnessThresholdOffset, threshold, key, type, level});
                }
            }
        }
    }
    return ScanResult::Ok;
}

std::string format_thresholds(const std::vector<std::uint32_t>& values)
{
    std::string out;
    const std::size_t shown = std::min<std::size_t>(values.size(), 8u);
    for (std::size_t i = 0; i < shown; ++i) {
        if (i != 0)
            out += ",";
        char number[24]{};
        std::snprintf(number, sizeof(number), "%u", static_cast<unsigned>(values[i]));
        out += number;
    }
    if (values.size() > shown)
        out += ",...";
    return out;
}

void report_table_changes(const std::vector<ThresholdEntry>& entries) noexcept
{
    // Group rows by key/type so the log stays readable and only changes are reported.
    std::vector<TableGroup> groups;
    for (const auto& entry : entries) {
        const int skill = skill_for_type(entry.type);
        if (skill < 0)
            continue;
        TableGroup* group = nullptr;
        for (auto& candidate : groups) {
            if (candidate.key == entry.key && candidate.type == entry.type) {
                group = &candidate;
                break;
            }
        }
        if (group == nullptr) {
            groups.push_back(TableGroup{});
            group = &groups.back();
            group->key = entry.key;
            group->type = entry.type;
            group->rate = rate_for_entry(entry.key, skill);
        }
        const ThresholdPatch* patch = find_patch(entry.address);
        group->base.push_back(patch != nullptr ? patch->base : entry.current);
    }

    std::string signature;
    for (const auto& group : groups) {
        char header[96]{};
        std::snprintf(header, sizeof(header), "%08X:%d:%.3f:", static_cast<unsigned>(group.key),
                      static_cast<unsigned>(group.type), group.rate);
        signature += header;
        for (const std::uint32_t value : group.base) {
            signature += std::to_string(value);
            signature += ',';
        }
    }
    if (signature == g_last_table_signature)
        return;
    g_last_table_signature = signature;

    for (const auto& group : groups) {
        const int skill = skill_for_type(group.type);
        const int who = character_for_key(group.key);
        std::vector<std::uint32_t> scaled;
        scaled.reserve(group.base.size());
        for (const std::uint32_t value : group.base)
            scaled.push_back(scaled_progress_threshold(value, group.rate));
        const std::string before = format_thresholds(group.base);
        const std::string after = format_thresholds(scaled);
        const char* owner = who >= 0 ? kCharacterNames[static_cast<std::size_t>(who)] : "shared";
        log_format("training-rate: FITNESS table key=0x%08X (%s) type=%d (%s) x%.2f thresholds [%s] -> [%s]",
                   static_cast<unsigned>(group.key), owner, group.type,
                   kSkillNames[static_cast<std::size_t>(skill)], group.rate, before.c_str(), after.c_str());
    }
}

bool apply_fitness_thresholds() noexcept
{
    std::vector<ThresholdEntry> entries;
    const ScanResult result = scan_fitness_thresholds(entries);
    if (result != ScanResult::Ok) {
        if (result == ScanResult::NotReady && g_rates.any_boost() && !g_map_wait_logged) {
            g_map_wait_logged = true;
            logLine("training-rate: waiting for the FITNESS table (game still loading)");
        }
        return false;
    }
    g_map_wait_logged = false;

    if (entries.empty()) {
        if (!g_empty_table_logged) {
            g_empty_table_logged = true;
            logLine("training-rate: FITNESS map reachable but no Strength/Cardio/Focus rows were found");
        }
        g_active_patches = 0;
        return false;
    }
    g_empty_table_logged = false;

    g_active_patches = 0;
    for (const auto& entry : entries) {
        const int skill = skill_for_type(entry.type);
        if (skill < 0)
            continue;

        ThresholdPatch* patch = find_patch(entry.address);
        if (patch == nullptr) {
            g_patches.push_back(ThresholdPatch{entry.address, entry.current, entry.current, entry.key, skill});
            patch = &g_patches.back();
        }

        // If memory is neither the value we wrote nor the value we found at
        // first, the game replaced the row. Treat its new value as the base.
        if (entry.current != patch->applied)
            patch->base = entry.current;

        const double rate = rate_for_entry(patch->key, skill);
        const std::uint32_t desired = scaled_progress_threshold(patch->base, rate);
        if (entry.current != desired) {
            if (write_u32(entry.address, desired)) {
                patch->applied = desired;
            } else {
                if (!g_write_failed_logged) {
                    g_write_failed_logged = true;
                    log_format("training-rate: could not write FITNESS threshold at 0x%llX (error %lu)",
                               static_cast<unsigned long long>(entry.address),
                               static_cast<unsigned long>(GetLastError()));
                }
                patch->applied = entry.current;
            }
        } else {
            patch->applied = entry.current;
        }

        if (patch->applied != patch->base)
            ++g_active_patches;
    }

    if (!g_map_found_logged && !entries.empty()) {
        g_map_found_logged = true;
        log_format("training-rate: FITNESS table found (%zu progress rows)", entries.size());
    }
    report_table_changes(entries);
    return true;
}

void run_frame(std::uint64_t now) noexcept
{
    static std::uint64_t next_config_ms = 0;
    static std::uint64_t next_table_ms = 0;
    static std::uint64_t next_gate_ms = 0;

    if (now >= next_config_ms) {
        next_config_ms = now + kConfigCheckMs;
        reload_config_if_changed(false);
    }

    if (getGameVersion() != kGameBuildStamp) {
        if (!g_build_logged) {
            g_build_logged = true;
            log_format("training-rate: untested game build %u (made for 1.0.2.1, %u); staying idle",
                       static_cast<unsigned>(getGameVersion()), static_cast<unsigned>(kGameBuildStamp));
        }
        return;
    }

    if (g_image_base == 0u) {
        g_image_base = reinterpret_cast<std::uintptr_t>(getGameBase());
        if (g_image_base == 0u) {
            if (!g_image_logged) {
                g_image_logged = true;
                logLine("training-rate: waiting for the game image (ViceHook getGameBase returned 0)");
            }
            return;
        }
        log_format("training-rate: game image 0x%llX (build 1.0.2.1) - mod active",
                   static_cast<unsigned long long>(g_image_base));
    }

    const bool threshold_work = g_rates.any_boost() || g_active_patches != 0u;
    const bool timer_work = g_rates.no_decay || any_timer_guards_active();
    if (!g_rates.no_decay)
        reset_no_decay_locks();

    if (!threshold_work && !timer_work) {
        if (!g_idle_logged) {
            g_idle_logged = true;
            logLine("training-rate: all multipliers are 1.0 and no_decay is off - idle (edit TrainingRate.ini to enable)");
        }
        return;
    }
    g_idle_logged = false;

    if (timer_work) {
        if (now >= next_gate_ms) {
            next_gate_ms = now + 100;
            g_gated = vh::invoke<bool>(kHashIsPlayerSwitchInProgress) ||
                      vh::invoke<bool>(kHashIsScreenFadedOut);
        }
        if (g_gated) {
            g_scanner.forget();
            reset_no_decay_locks();
        } else {
            ArenaOps ops{};
            ops.query_arena = &query_arena_cb;
            ops.read_bytes = &read_bytes_cb;
            ops.replace_bytes = &replace_bytes_cb;
            const unsigned ready_mask = g_scanner.poll(static_cast<double>(now) / 1000.0, ops);

            if (g_rates.no_decay) {
                if (!g_no_decay_wait_logged) {
                    g_no_decay_wait_logged = true;
                    logLine("training-rate: no-decay: locating Strength/Cardio story data...");
                }
                if (!g_no_decay_active_logged && (ready_mask & 0x3u) != 0u) {
                    g_no_decay_active_logged = true;
                    logLine("training-rate: no-decay: Strength/Cardio decay guard active");
                }
                for (int who = 0; who < kCharacterCount; ++who)
                    process_no_decay(who, ops, ready_mask);
            } else {
                // no_decay was turned off: put the original timer dates back.
                for (int who = 0; who < kCharacterCount; ++who)
                    restore_no_decay_timers(who, ops, ready_mask);
                reset_no_decay_locks();
            }
        }
        commit_timer_guard_state();
    }

    if (!threshold_work || now < next_table_ms)
        return;
    next_table_ms = now + kTableScanMs;
    (void)apply_fitness_thresholds();
}

// ViceHook cooperative script fiber (game script thread). Must loop forever.
void script_main()
{
    if (const std::wstring dir = module_directory(); !dir.empty()) {
        g_config_path = dir + kConfigFileName;
        g_timer_state_path = dir + L"TrainingRate.timers.txt";
    }

    write_default_config_if_missing();
    reload_config_if_changed(true);
    load_timer_guard_state();
    log_format("training-rate: initialized v%s (VODKA native / ViceHook; threshold multiplier + optional no-decay; game build %u)",
               kModVersion, static_cast<unsigned>(getGameVersion()));

    for (;;) {
        try {
            run_frame(GetTickCount64());
        } catch (...) {
            logLine("training-rate: internal error caught; continuing");
            WAIT(1000);
        }
        WAIT(0);
    }
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID /*reserved*/)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
        scriptRegister(module, &script_main);
    } else if (reason == DLL_PROCESS_DETACH) {
        scriptUnregister(module);
    }
    return TRUE;
}
