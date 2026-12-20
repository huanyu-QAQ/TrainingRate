#pragma once

// Training Rate - portable core for the GTA VI 1.0.2.1 training-progress multiplier.
//
// This file has no Windows / VISE dependency. It contains:
//   * the ScriptCharacterPhysique record layout and the story-VM arena scanner
//     (ported from Kerosene's training_data.cpp and VISE's training_levels.hpp,
//      both MIT, verified against GTA VI Xbox Series 1.0.2.1),
//   * the INI rate parser, and
//   * the pure progress-scaling state machine.
//
// The plugin (src/plugin.cpp) supplies memory read/write callbacks and the
// native calls that settle a level-up. The tests (tests/) exercise everything
// here against an in-memory arena.

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace training_rate {

// ---------------------------------------------------------------------------
// Identities and layout (GTA VI Xbox Series 1.0.2.1)
// ---------------------------------------------------------------------------

inline constexpr int kCharacterCount = 2;
inline constexpr int kSkillCount = 3;
inline constexpr int kSkillCountNonFocus = 2;

inline constexpr std::array<uint32_t, kCharacterCount> kCharacterHashes = {
    0x072B3FF4u, // joaat32("player_jason")
    0xD058819Fu, // joaat32("player_lucia")
};
inline constexpr std::array<uint32_t, kCharacterCount> kScopeHashes = {
    0x25350E5Cu, // Jason story scope
    0xB3634B85u, // Lucia story scope
};
inline constexpr std::array<const char*, kCharacterCount> kCharacterNames = {
    "Jason",
    "Lucia",
};
inline constexpr std::array<const char*, kSkillCount> kSkillNames = {
    "Strength",
    "Cardio",
    "Focus",
};
inline constexpr uint32_t kStatPrefixHash = 0x29BF0DEEu;
inline constexpr std::array<uint32_t, kSkillCount> kStatSkillHashes = {
    0xBA36579Au, // Strength CurrentLevel
    0x151FA137u, // Cardio CurrentLevel
    0xE391E9E5u, // Focus CurrentLevel
};

// Story VM arena globals on the 1.0.2.1 Xbox Series image.
inline constexpr uint32_t kArenaBaseRva = 0x0ABCE178u;
inline constexpr uint32_t kArenaSizeRva = 0x0ABCE1B0u;
inline constexpr uint32_t kMapTypeRva = 0x0ABC4750u;
inline constexpr uint32_t kExpectedCoffTimestamp = 0x6AF783D4u;
inline constexpr uint64_t kExpectedImageSize = 0x0B06D000ull;

inline constexpr std::size_t kMinArenaSize = 4096u;
inline constexpr std::size_t kMaxArenaSize = 64u * 1024u * 1024u;
inline constexpr std::size_t kArenaChunkBytes = 64u * 1024u;
inline constexpr std::size_t kArenaScanBudgetBytes = 1024u * 1024u;

inline constexpr int kTopRegularLevel = 3; // regular levels count from 0
inline constexpr int kSessionsPerLevel = 3;
inline constexpr int kRewardPerLevel = 10; // +10 max health/stamina per regular level
inline constexpr int kAttrMuscle = 29;
inline constexpr int kAttrMaxHealth = 30;
inline constexpr int kAttrMaxStamina = 31;
inline constexpr int kAttrMaxRank = 1000;

enum class Skill : int {
    Strength = 0, // Fitness app Strength -> maximum health
    Cardio = 1,   // Fitness app Cardio -> maximum stamina
    Focus = 2,    // Fitness app Focus -> Combat Focus / slow-motion aim
};

inline constexpr int skill_index(Skill skill) noexcept { return static_cast<int>(skill); }

inline constexpr int highest_level_index(int who, Skill skill) noexcept
{
    return (who == 1 && skill == Skill::Strength) ? 4 : kTopRegularLevel;
}

inline constexpr int max_sessions(Skill skill) noexcept
{
    return skill == Skill::Focus ? 0 : kSessionsPerLevel;
}

// SkillValue layout: { int32 level; int32 points; int32 sessions; }
struct SkillValue {
    int32_t level = 0;
    int32_t points = 0;
    int32_t sessions = 0;

    bool operator==(const SkillValue&) const noexcept = default;
};

// Strength/Cardio only. A normal workout completion raises `sessions` and
// resets `points` to zero; a normal level-up raises `level` and resets the
// other two fields. Those are progress. Only a lower level, fewer completed
// workouts at the same level, or fewer points with the same workout count are
// the inactivity regression the game's workout-window timers produce.
inline constexpr bool training_progress_regressed(const SkillValue& previous, const SkillValue& current) noexcept
{
    if (current.level != previous.level)
        return current.level < previous.level;
    if (current.sessions != previous.sessions)
        return current.sessions < previous.sessions;
    return current.points < previous.points;
}

// ScriptCharacterPhysique (after its 8-byte header).
struct Record {
    uint32_t character = 0u;
    int32_t body = 0;
    int32_t weight = 0;
    int32_t weight_points = 0;
    float weight_change = 0.0f;
    SkillValue strength{};
    SkillValue cardio{};
    int32_t focus_level = 0;
    int32_t focus_points = 0;
    int32_t update_stamp = 0;
};
static_assert(sizeof(SkillValue) == 12, "SkillValue must match the 1.0.2.1 record layout");
static_assert(offsetof(Record, strength) == 20 && offsetof(Record, cardio) == 32 &&
                  offsetof(Record, focus_level) == 44,
              "Record field offsets must match ScriptCharacterPhysique");

inline constexpr bool is_valid_character(int who) noexcept
{
    return who == 0 || who == 1;
}

inline constexpr bool is_allowed_value(int who, Skill skill, SkillValue v) noexcept
{
    return is_valid_character(who) && v.level >= 0 && v.level <= highest_level_index(who, skill) &&
           v.points >= 0 && v.sessions >= 0 && v.sessions <= max_sessions(skill);
}

inline constexpr SkillValue extract_skill(const Record& r, Skill skill) noexcept
{
    if (skill == Skill::Strength)
        return r.strength;
    if (skill == Skill::Cardio)
        return r.cardio;
    return SkillValue{r.focus_level, r.focus_points, 0};
}

// Strength presentation: types 0..15 are 4 strength x 4 weight tiers; Lucia's
// fifth strength level (index 4) is type 16 at any weight.
inline constexpr int32_t body_type_for(int32_t strength_level, int32_t weight_tier) noexcept
{
    return std::min<int32_t>(16, 4 * std::clamp<int32_t>(strength_level, 0, 4) + std::clamp<int32_t>(weight_tier, 0, 3));
}

// Muscle attribute presentation rank for a strength level.
inline constexpr int32_t muscle_rank_for_strength(int who, int32_t level) noexcept
{
    constexpr std::array<int32_t, 5> kMuscle = {40, 60, 80, 90, 100};
    const int32_t l = std::clamp<int32_t>(level, 0, highest_level_index(who, Skill::Strength));
    if (who == 0 && l == kTopRegularLevel)
        return 100;
    return kMuscle[static_cast<std::size_t>(l)];
}

// Number of regular strength/cardio levels between two indices. Lucia's special
// strength index 4 and Focus award no attribute delta.
inline constexpr int32_t reward_steps(Skill skill, int32_t from_level, int32_t to_level) noexcept
{
    if (skill == Skill::Focus)
        return 0;
    return std::clamp<int32_t>(to_level, 0, kTopRegularLevel) -
           std::clamp<int32_t>(from_level, 0, kTopRegularLevel);
}

// Training progress thresholds live in the game's FITNESS table (24-byte rows
// returned by PLAYER::_GET_PLAYER_FITNESS_LEVEL_ENTRY, field +0x08). The game's
// training scripts compute percentages as gain*100/threshold and compare the
// accumulated points against the same threshold, so dividing the threshold by
// the configured rate multiplies the effective gain and the displayed percent.
inline std::uint32_t scaled_progress_threshold(std::uint32_t original, double rate) noexcept
{
    if (original == 0u || !(rate > 1.0))
        return original;
    const long long rounded = std::llround(static_cast<double>(original) / rate);
    if (rounded < 1)
        return 1u;
    if (rounded > static_cast<long long>(original))
        return original;
    return static_cast<std::uint32_t>(rounded);
}

inline constexpr int32_t sanity_max_levels = kAttrMaxRank;

// ---------------------------------------------------------------------------
// Rates and INI parsing
// ---------------------------------------------------------------------------

struct Rates {
    double health = 1.0;  // Strength -> maximum health progress
    double stamina = 1.0; // Cardio -> maximum stamina progress
    double focus = 1.0;   // Focus progress

    constexpr double get(Skill skill) const noexcept
    {
        switch (skill) {
        case Skill::Strength: return health;
        case Skill::Cardio: return stamina;
        case Skill::Focus: return focus;
        }
        return 1.0;
    }
};

inline constexpr double kMinRate = 1.0;
inline constexpr double kMaxRate = 20.0;

inline double clamp_rate(double value) noexcept
{
    if (!std::isfinite(value))
        return 1.0;
    return std::clamp(value, kMinRate, kMaxRate);
}

struct RateConfig {
    Rates global{};
    std::optional<Rates> jason{};
    std::optional<Rates> lucia{};
    // [features] no_decay: stop the game's workout-window timer from taking
    // back Strength/Cardio progress or levels when the player stops training.
    bool no_decay = false;

    constexpr double rate_for(int who, Skill skill) const noexcept
    {
        if (who == 0 && jason.has_value())
            return jason->get(skill);
        if (who == 1 && lucia.has_value())
            return lucia->get(skill);
        return global.get(skill);
    }

    constexpr bool any_boost() const noexcept
    {
        auto boosted = [](const Rates& r) { return r.health > 1.0 || r.stamina > 1.0 || r.focus > 1.0; };
        return boosted(global) || (jason.has_value() && boosted(*jason)) || (lucia.has_value() && boosted(*lucia));
    }
};

namespace detail {

struct PartialRates {
    std::optional<double> health;
    std::optional<double> stamina;
    std::optional<double> focus;

    bool empty() const noexcept { return !health && !stamina && !focus; }
    void apply_to(Rates& r) const noexcept
    {
        if (health)
            r.health = *health;
        if (stamina)
            r.stamina = *stamina;
        if (focus)
            r.focus = *focus;
    }
};

inline std::string_view trim(std::string_view text) noexcept
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' || text.front() == '\n'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n'))
        text.remove_suffix(1);
    return text;
}

inline bool iequals(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z')
            ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb)
            return false;
    }
    return true;
}

inline std::optional<bool> parse_bool(std::string_view value) noexcept
{
    if (iequals(value, "true") || value == "1" || iequals(value, "yes") || iequals(value, "on"))
        return true;
    if (iequals(value, "false") || value == "0" || iequals(value, "no") || iequals(value, "off"))
        return false;
    return std::nullopt;
}

} // namespace detail

// Parses the simple INI used by TrainingRate.ini. Always fills `out` from
// defaults; returns human-readable notes about ignored/bad lines.
inline std::vector<std::string> parse_rate_config(std::string_view text, RateConfig& out)
{
    std::vector<std::string> notes;
    out = RateConfig{};

    // Strip a UTF-8 BOM.
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.remove_prefix(3);
    }

    detail::PartialRates global_partial{};
    detail::PartialRates jason_partial{};
    detail::PartialRates lucia_partial{};
    std::optional<bool> no_decay{};
    enum class Section { Global, Jason, Lucia, Features } section = Section::Global;

    std::size_t line_no = 0;
    while (!text.empty()) {
        ++line_no;
        const std::size_t nl = text.find('\n');
        std::string_view line = (nl == std::string_view::npos) ? text : text.substr(0, nl);
        text = (nl == std::string_view::npos) ? std::string_view{} : text.substr(nl + 1);
        line = detail::trim(line);
        if (line.empty() || line.front() == ';' || line.front() == '#')
            continue;
        // Inline comments (Kerosene/VODKA INI style).
        const std::size_t comment = line.find_first_of(";#");
        if (comment != std::string_view::npos)
            line = detail::trim(line.substr(0, comment));
        if (line.empty())
            continue;

        if (line.front() == '[') {
            const std::size_t close = line.find(']');
            if (close == std::string_view::npos) {
                notes.push_back("line " + std::to_string(line_no) + ": missing ]");
                continue;
            }
            const std::string_view name = detail::trim(line.substr(1, close - 1));
            if (detail::iequals(name, "rates") || detail::iequals(name, "global")) {
                section = Section::Global;
            } else if (detail::iequals(name, "jason")) {
                section = Section::Jason;
            } else if (detail::iequals(name, "lucia")) {
                section = Section::Lucia;
            } else if (detail::iequals(name, "features")) {
                section = Section::Features;
            } else {
                notes.push_back("line " + std::to_string(line_no) + ": unknown section [" + std::string(name) + "]");
                section = Section::Global;
            }
            continue;
        }

        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            notes.push_back("line " + std::to_string(line_no) + ": expected key = value");
            continue;
        }
        const std::string_view key = detail::trim(line.substr(0, eq));
        const std::string_view raw_value = detail::trim(line.substr(eq + 1));

        if (detail::iequals(key, "no_decay") || detail::iequals(key, "prevent_decay") ||
            detail::iequals(key, "lock_gains") || detail::iequals(key, "permanent")) {
            if (section != Section::Features) {
                notes.push_back("line " + std::to_string(line_no) + ": no_decay belongs in [features]");
                continue;
            }
            const std::optional<bool> parsed_bool = detail::parse_bool(raw_value);
            if (parsed_bool.has_value()) {
                no_decay = *parsed_bool;
            } else if (raw_value.empty()) {
                notes.push_back("line " + std::to_string(line_no) + ": empty value");
            } else {
                notes.push_back("line " + std::to_string(line_no) + ": not a boolean: " + std::string(raw_value));
            }
            continue;
        }
        if (section == Section::Features) {
            notes.push_back("line " + std::to_string(line_no) + ": unknown key " + std::string(key));
            continue;
        }

        std::optional<double> parsed;
        {
            std::string token(raw_value);
            if (!token.empty()) {
                char* end = nullptr;
                errno = 0;
                const double v = std::strtod(token.c_str(), &end);
                if (end != token.c_str() + token.size()) {
                    notes.push_back("line " + std::to_string(line_no) + ": not a number: " + token);
                } else if (!std::isfinite(v)) {
                    notes.push_back("line " + std::to_string(line_no) + ": value is not finite");
                } else {
                    const double clamped = clamp_rate(v);
                    if (clamped != v)
                        notes.push_back("line " + std::to_string(line_no) + ": clamped to " + std::to_string(clamped));
                    parsed = clamped;
                }
            }
        }
        if (!parsed) {
            if (raw_value.empty())
                notes.push_back("line " + std::to_string(line_no) + ": empty value");
            continue;
        }

        detail::PartialRates* dst = nullptr;
        if (section == Section::Global)
            dst = &global_partial;
        else if (section == Section::Jason)
            dst = &jason_partial;
        else
            dst = &lucia_partial;

        if (detail::iequals(key, "health") || detail::iequals(key, "strength")) {
            dst->health = *parsed;
        } else if (detail::iequals(key, "stamina") || detail::iequals(key, "cardio")) {
            dst->stamina = *parsed;
        } else if (detail::iequals(key, "focus")) {
            dst->focus = *parsed;
        } else {
            notes.push_back("line " + std::to_string(line_no) + ": unknown key " + std::string(key));
        }
    }

    global_partial.apply_to(out.global);
    if (!jason_partial.empty()) {
        Rates r = out.global;
        jason_partial.apply_to(r);
        out.jason = r;
    }
    if (!lucia_partial.empty()) {
        Rates r = out.global;
        lucia_partial.apply_to(r);
        out.lucia = r;
    }
    if (no_decay.has_value())
        out.no_decay = *no_decay;
    return notes;
}

// ---------------------------------------------------------------------------
// Story VM arena scanner
// ---------------------------------------------------------------------------

struct ArenaBounds {
    std::uintptr_t base = 0u;
    std::size_t size = 0u;
    std::uintptr_t map_type = 0u;

    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return base != 0u && size >= kMinArenaSize && size <= kMaxArenaSize &&
               base <= (~std::uintptr_t{0} - size);
    }
    [[nodiscard]] constexpr bool contains(std::uintptr_t p, std::size_t n) const noexcept
    {
        return p >= base && n <= size && (p - base) <= (size - n);
    }
    constexpr bool operator==(const ArenaBounds&) const noexcept = default;
};

struct ArenaOps {
    void* ctx = nullptr;
    bool (*query_arena)(void* ctx, ArenaBounds& out) noexcept = nullptr;
    bool (*read_bytes)(void* ctx, std::uintptr_t addr, void* out, std::size_t size) noexcept = nullptr;
    bool (*replace_bytes)(void* ctx, std::uintptr_t addr, const void* before, const void* after,
                          std::size_t size) noexcept = nullptr;
};

struct MapHeader {
    std::uintptr_t type = 0u;
    uint32_t count = 0u;
    uint32_t capacity = 0u;
    std::uintptr_t stride = 0u;
    std::uintptr_t flags = 0u;
    std::uintptr_t descriptor = 0u;
};
struct MapEntry {
    uint64_t bucket = 0u;
    uint64_t key = 0u;
    std::uintptr_t owner = 0u;
};
struct Owner {
    uint8_t prefix[12]{};
    uint32_t character = 0u;
    uint32_t index = 0u;
    uint32_t scope = 0u;
    uint8_t other_fields[56]{};
    std::uintptr_t physique = 0u;
};
static_assert(sizeof(MapHeader) == 40 && sizeof(MapEntry) == 24 && offsetof(Owner, physique) == 0x50,
              "story VM map structs must match the 1.0.2.1 layout");

struct Binding {
    std::uintptr_t map = 0u;
    uint32_t slot = 0u;
};

struct WriteResult {
    bool ok = false;
    SkillValue old_value{};
    SkillValue new_value{};
    bool level_changed = false;
};

class ArenaScanner {
public:
    void forget() noexcept
    {
        arena_ = {};
        bound_ = {};
        found_ = {};
        ambiguous_ = {};
        scan_offset_ = 0u;
        retry_at_ = 0.0;
        missed_passes_ = 0;
    }

    [[nodiscard]] bool ready(int who) const noexcept
    {
        return is_valid_character(who) && bound_[static_cast<std::size_t>(who)].map != 0u;
    }

    // Base of the ScriptCharacterPhysique object (its 8-byte header is at
    // +0, the Record follows at +8, and the script-side progress/timer arrays
    // live at +0x58..+0x70 in the same object). Resolves and re-validates the
    // binding on every call, so a moved/GC'd object is never written through.
    [[nodiscard]] bool physique_address(int who, const ArenaOps& ops, std::uintptr_t& out) const noexcept
    {
        out = 0u;
        Record r{};
        std::uintptr_t field = 0u;
        if (!is_valid_character(who) || !resolve(bound_[static_cast<std::size_t>(who)], who, r, field, ops))
            return false;
        out = field - sizeof(std::uintptr_t);
        return out != 0u;
    }

    // Advances arena scanning by at most 1 MiB and re-validates existing
    // bindings. Returns a readiness mask (bit 0 = Jason, bit 1 = Lucia).
    unsigned poll(double now_sec, const ArenaOps& ops) noexcept
    {
        if (ops.query_arena == nullptr || ops.read_bytes == nullptr) {
            forget();
            return 0u;
        }
        ArenaBounds live{};
        if (!ops.query_arena(ops.ctx, live)) {
            forget();
            return 0u;
        }
        if (!(live == arena_)) {
            forget();
            arena_ = live;
        }
        if (!arena_.valid())
            return 0u;

        unsigned mask = 0u;
        Record r{};
        std::uintptr_t addr = 0u;
        for (int who = 0; who < kCharacterCount; ++who) {
            const std::size_t wi = static_cast<std::size_t>(who);
            if (resolve(bound_[wi], who, r, addr, ops)) {
                mask |= (1u << wi);
            } else {
                bound_[wi] = {};
            }
        }

        if ((scan_offset_ == 0u && mask == 0x3u) || now_sec < retry_at_)
            return mask;

        constexpr int kScanBatches = static_cast<int>(kArenaScanBudgetBytes / kArenaChunkBytes);
        for (int batch = 0; batch < kScanBatches && scan_offset_ < arena_.size; ++batch) {
            const std::size_t bytes = std::min<std::size_t>(sizeof(chunk_), arena_.size - scan_offset_);
            const std::uintptr_t start = arena_.base + scan_offset_;
            if (!ops.read_bytes(ops.ctx, start, chunk_.data(), bytes)) {
                forget();
                return 0u;
            }
            const std::size_t words = bytes / sizeof(std::uintptr_t);
            for (std::size_t i = 0u; i < words; ++i) {
                if (chunk_[i] == arena_.map_type)
                    inspect_map(start + i * sizeof(std::uintptr_t), ops);
            }
            scan_offset_ += bytes;
        }

        if (scan_offset_ < arena_.size)
            return mask;

        mask = 0u;
        for (int who = 0; who < kCharacterCount; ++who) {
            const std::size_t wi = static_cast<std::size_t>(who);
            bound_[wi] = ambiguous_[wi] ? Binding{} : found_[wi];
            if (resolve(bound_[wi], who, r, addr, ops))
                mask |= (1u << wi);
            found_[wi] = {};
            ambiguous_[wi] = false;
        }
        scan_offset_ = 0u;
        missed_passes_ = (mask != 0x3u) ? std::min(missed_passes_ + 1, 5) : 0;
        const double backoff = std::min(30.0, 2.0 * static_cast<double>(1 << std::max(0, missed_passes_ - 1)));
        retry_at_ = std::isfinite(now_sec) ? (now_sec + backoff) : 0.0;
        return mask;
    }

    [[nodiscard]] bool read_skill(int who, Skill skill, SkillValue& out, const ArenaOps& ops) const noexcept
    {
        Record r{};
        std::uintptr_t addr = 0u;
        if (!is_valid_character(who) || !resolve(bound_[static_cast<std::size_t>(who)], who, r, addr, ops))
            return false;
        out = extract_skill(r, skill);
        return true;
    }

    [[nodiscard]] WriteResult write_skill(int who, Skill skill, SkillValue desired, const ArenaOps& ops) const noexcept
    {
        WriteResult result{};
        if (!is_valid_character(who) || !is_allowed_value(who, skill, desired) || ops.query_arena == nullptr ||
            ops.read_bytes == nullptr || ops.replace_bytes == nullptr)
            return result;

        ArenaBounds live{};
        Record r{};
        std::uintptr_t base = 0u;
        if (!ops.query_arena(ops.ctx, live) || !arena_.valid() || !(live == arena_) ||
            !resolve(bound_[static_cast<std::size_t>(who)], who, r, base, ops))
            return result;

        const SkillValue old = extract_skill(r, skill);
        if (old == desired) {
            result.ok = true;
            result.old_value = old;
            result.new_value = desired;
            result.level_changed = false;
            return result;
        }

        const std::size_t bytes = (skill == Skill::Focus) ? (2u * sizeof(int32_t)) : sizeof(SkillValue);
        const std::uintptr_t field =
            base + (skill == Skill::Strength ? offsetof(Record, strength)
                                             : (skill == Skill::Cardio ? offsetof(Record, cardio)
                                                                       : offsetof(Record, focus_level)));
        if (!ops.replace_bytes(ops.ctx, field, &old, &desired, bytes))
            return result;

        if (skill == Skill::Strength) {
            const int32_t shape = body_type_for(desired.level, r.weight);
            if (shape != r.body &&
                !ops.replace_bytes(ops.ctx, base + offsetof(Record, body), &r.body, &shape, sizeof(shape))) {
                (void)ops.replace_bytes(ops.ctx, field, &desired, &old, bytes);
                return result;
            }
        }

        SkillValue verify{};
        if (!read_skill(who, skill, verify, ops) || !(verify == desired))
            return result;

        result.ok = true;
        result.old_value = old;
        result.new_value = desired;
        result.level_changed = (old.level != desired.level);
        return result;
    }

private:
    template <class T>
    [[nodiscard]] bool load_at(std::uintptr_t p, T& out, const ArenaOps& ops) const noexcept
    {
        return arena_.contains(p, sizeof(T)) && ops.read_bytes(ops.ctx, p, &out, sizeof(T));
    }

    [[nodiscard]] bool header_at(std::uintptr_t p, MapHeader& h, const ArenaOps& ops) const noexcept
    {
        return load_at(p, h, ops) && h.type == arena_.map_type && h.stride == sizeof(MapEntry) && h.count > 0u &&
               h.count <= h.capacity && h.capacity <= 256u &&
               arena_.contains(p, sizeof(MapHeader) + static_cast<std::size_t>(h.capacity) * sizeof(MapEntry));
    }

    [[nodiscard]] bool resolve(Binding b, int who, Record& r, std::uintptr_t& out_field, const ArenaOps& ops) const noexcept
    {
        if (!is_valid_character(who) || b.map == 0u)
            return false;
        const std::size_t wi = static_cast<std::size_t>(who);
        MapHeader h{};
        MapEntry e{};
        Owner owner{};
        if (!header_at(b.map, h, ops) || b.slot >= h.capacity ||
            !load_at(b.map + sizeof(MapHeader) + static_cast<std::size_t>(b.slot) * sizeof(MapEntry), e, ops) ||
            e.key != kCharacterHashes[wi] || !load_at(e.owner, owner, ops) ||
            owner.character != kCharacterHashes[wi] || owner.index != static_cast<uint32_t>(who) ||
            owner.scope != kScopeHashes[wi] ||
            !arena_.contains(owner.physique, sizeof(std::uintptr_t) + sizeof(Record)))
            return false;
        out_field = owner.physique + sizeof(std::uintptr_t);
        return load_at(out_field, r, ops) && r.character == kCharacterHashes[wi] &&
               is_allowed_value(who, Skill::Strength, r.strength) &&
               is_allowed_value(who, Skill::Cardio, r.cardio) && r.weight >= 0 && r.weight <= 3 && r.body >= 0 &&
               r.body <= 4 * highest_level_index(who, Skill::Strength) + 3 && r.focus_level >= 0 &&
               r.focus_level <= kTopRegularLevel && r.focus_points >= 0;
    }

    void inspect_map(std::uintptr_t p, const ArenaOps& ops) noexcept
    {
        MapHeader h{};
        if (!header_at(p, h, ops))
            return;
        std::array<MapEntry, 256> entries{};
        if (!ops.read_bytes(ops.ctx, p + sizeof(MapHeader), entries.data(),
                            static_cast<std::size_t>(h.capacity) * sizeof(MapEntry)))
            return;
        for (uint32_t i = 0u; i < h.capacity; ++i) {
            const int who = (entries[i].key == kCharacterHashes[0]) ? 0
                            : (entries[i].key == kCharacterHashes[1]) ? 1
                                                                      : -1;
            if (who < 0)
                continue;
            const std::size_t wi = static_cast<std::size_t>(who);
            const Binding candidate{p, i};
            Record r{};
            std::uintptr_t address = 0u;
            std::uintptr_t previous = 0u;
            if (!resolve(candidate, who, r, address, ops))
                continue;
            if (found_[wi].map != 0u && (!resolve(found_[wi], who, r, previous, ops) || previous != address))
                ambiguous_[wi] = true;
            found_[wi] = candidate;
        }
    }

    ArenaBounds arena_{};
    std::array<Binding, kCharacterCount> bound_{};
    std::array<Binding, kCharacterCount> found_{};
    std::array<bool, kCharacterCount> ambiguous_{};
    std::size_t scan_offset_ = 0u;
    double retry_at_ = 0.0;
    int missed_passes_ = 0;
    std::array<std::uintptr_t, kArenaChunkBytes / sizeof(std::uintptr_t)> chunk_{};
};

// ---------------------------------------------------------------------------
// Progress scaler
// ---------------------------------------------------------------------------
//
// The Fitness app record gives each lead three skill records:
//   Strength / Cardio: { level, points, completed workouts (0..3) }
//   Focus:             { level, points }
// Three completed workouts promote a level; points is the finer progress
// value the app shows inside the level.
//
// The scaler observes every *game-made* change from the last value it expected
// (the value it last saw or wrote) and scales that gain:
//   * points gain:  cur.points + (rate - 1) * delta, with a fractional carry,
//   * workout gain: normalized units U = level * 3 + sessions; every observed
//     +1 is multiplied by `rate`, a fraction is carried, and U rolls over into
//     levels (sessions normalized to 0..2) so a boosted session can promote.
// Levels this mod adds itself are reported through BoostPlan::extra_levels so
// the plugin can settle the same stat/reward changes the game's award would.
//
// Only gains are scaled: rate 1.0 disables the effect, values below 1.0 are
// clamped to 1.0, and progress losses / resets simply re-baseline.

inline constexpr double kPlausiblePointGain = 1000.0;

struct BoostPlan {
    bool write = false;
    SkillValue target{};
    int extra_levels = 0; // levels this mod adds beyond the currently observed value
    double new_session_credit = 0.0;
    double new_point_credit = 0.0;
};

class Scaler {
public:
    struct State {
        bool have = false;
        SkillValue expected{};
        double session_credit = 0.0;
        double point_credit = 0.0;
    };

    void reset() noexcept
    {
        for (auto& ch : states_)
            for (auto& s : ch)
                s = State{};
    }

    void reset_character(int who) noexcept
    {
        if (is_valid_character(who))
            states_[static_cast<std::size_t>(who)] = {};
    }

    // First sight (or after a scan/arena change): take the value as-is.
    void baseline(int who, Skill skill, SkillValue cur) noexcept
    {
        if (is_valid_character(who)) {
            State& s = state_for(who, skill);
            s.have = true;
            s.expected = cur;
            s.session_credit = 0.0;
            s.point_credit = 0.0;
        }
    }

    [[nodiscard]] BoostPlan observe(int who, Skill skill, SkillValue cur, double rate) noexcept
    {
        BoostPlan plan{};
        if (!is_valid_character(who))
            return plan;
        State& s = state_for(who, skill);
        if (!s.have) {
            baseline(who, skill, cur);
            return plan;
        }
        if (cur == s.expected)
            return plan;
        if (!is_allowed_value(who, skill, cur)) {
            rebaseline(s, cur);
            return plan;
        }

        const double m = clamp_rate(rate);
        const SkillValue base = s.expected;

        if (skill == Skill::Focus) {
            // Focus only has { level, points }.
            if (cur.level != base.level || cur.points < base.points) {
                rebaseline(s, cur);
                return plan;
            }
            const int32_t delta_points = cur.points - base.points;
            if (delta_points == 0) {
                s.expected = cur;
                return plan;
            }
            if (static_cast<double>(delta_points) > kPlausiblePointGain) {
                rebaseline(s, cur);
                return plan;
            }

            const double extra_f = s.point_credit + static_cast<double>(delta_points) * (m - 1.0);
            const int32_t extra = static_cast<int32_t>(std::floor(extra_f + 1e-9));
            const double credit = extra_f - static_cast<double>(extra);
            SkillValue target = cur;
            target.points = cur.points + extra;
            target.sessions = 0;
            plan.new_session_credit = s.session_credit;
            plan.new_point_credit = credit;
            if (target == cur) {
                s.expected = cur;
                s.point_credit = credit;
                return plan;
            }
            plan.write = true;
            plan.target = target;
            plan.extra_levels = 0;
            return plan;
        }

        // Strength / Cardio.
        if (cur.level < base.level) {
            rebaseline(s, cur);
            return plan;
        }
        if (cur.level == base.level && (cur.points < base.points || cur.sessions < base.sessions)) {
            rebaseline(s, cur);
            return plan;
        }

        const int32_t units_base = base.level * kSessionsPerLevel + base.sessions;
        const int32_t units_cur = cur.level * kSessionsPerLevel + cur.sessions;
        const int32_t delta_units = units_cur - units_base;
        if (delta_units < 0 || delta_units > kSessionsPerLevel) {
            // A bigger jump is a save load / scripted change, not one workout.
            rebaseline(s, cur);
            return plan;
        }
        int32_t delta_points = 0;
        if (cur.level == base.level && cur.points > base.points)
            delta_points = cur.points - base.points;
        if (static_cast<double>(delta_points) > kPlausiblePointGain) {
            rebaseline(s, cur);
            return plan;
        }
        if (delta_units == 0 && delta_points == 0) {
            rebaseline(s, cur);
            return plan;
        }

        const double extra_f = s.session_credit + static_cast<double>(delta_units) * (m - 1.0);
        const int32_t extra_units = static_cast<int32_t>(std::floor(extra_f + 1e-9));
        double new_session_credit = extra_f - static_cast<double>(extra_units);

        const double points_f = s.point_credit + static_cast<double>(delta_points) * (m - 1.0);
        const int32_t extra_points = static_cast<int32_t>(std::floor(points_f + 1e-9));
        double new_point_credit = points_f - static_cast<double>(extra_points);

        SkillValue target = cur;
        int extra_levels = 0;
        const int max_level = highest_level_index(who, skill);
        if (cur.level < max_level) {
            const int32_t max_units = (max_level + 1) * kSessionsPerLevel;
            const int32_t units_target = std::min(units_cur + extra_units, max_units);
            const int32_t level_target = units_target / kSessionsPerLevel;
            const int32_t sessions_target = units_target % kSessionsPerLevel;
            if (level_target > cur.level) {
                target.level = level_target;
                target.sessions = sessions_target;
                target.points = 0; // a promoted level starts its progress over
                extra_levels = level_target - cur.level;
                new_point_credit = 0.0;
            } else {
                target.sessions = sessions_target;
                target.points = cur.points + extra_points;
            }
        } else {
            // At the top level there is no further promotion; only points can grow.
            target.points = cur.points + extra_points;
            new_session_credit = 0.0;
        }

        plan.new_session_credit = new_session_credit;
        plan.new_point_credit = new_point_credit;
        if (target == cur) {
            s.expected = cur;
            s.session_credit = new_session_credit;
            s.point_credit = new_point_credit;
            return plan;
        }
        plan.write = true;
        plan.target = target;
        plan.extra_levels = extra_levels;
        return plan;
    }

    void commit(int who, Skill skill, const BoostPlan& plan) noexcept
    {
        if (!is_valid_character(who))
            return;
        State& s = state_for(who, skill);
        s.expected = plan.target;
        s.session_credit = plan.new_session_credit;
        s.point_credit = plan.new_point_credit;
    }

    // The write did not apply; forget the pending plan, keep the old expected
    // value so the same observation can be retried.
    void abandon(int who, Skill skill, SkillValue observed) noexcept
    {
        if (!is_valid_character(who))
            return;
        State& s = state_for(who, skill);
        s.expected = observed;
    }

    [[nodiscard]] const State& state(int who, Skill skill) const noexcept
    {
        return states_[static_cast<std::size_t>(who)][static_cast<std::size_t>(skill)];
    }

private:
    State& state_for(int who, Skill skill) noexcept
    {
        return states_[static_cast<std::size_t>(who)][static_cast<std::size_t>(skill)];
    }

    static void rebaseline(State& s, SkillValue cur) noexcept
    {
        s.have = true;
        s.expected = cur;
        s.session_credit = 0.0;
        s.point_credit = 0.0;
    }

    std::array<std::array<State, kSkillCount>, kCharacterCount> states_{};
};

} // namespace training_rate

