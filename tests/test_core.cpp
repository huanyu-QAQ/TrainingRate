// Offline tests for training_core.hpp (no game, no Windows APIs).
// Build with MSVC and run:  build\test_core.exe

#include "training_core.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace training_rate;

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        ++g_checks;                                                                  \
        if (!(cond)) {                                                               \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
            ++g_failures;                                                            \
        }                                                                            \
    } while (0)

void section(const char* name) { std::printf("-- %s\n", name); }

SkillValue sv(int level, int points, int sessions = 0)
{
    return SkillValue{level, points, sessions};
}

void test_threshold_scaling()
{
    section("fitness threshold scaling");
    CHECK(scaled_progress_threshold(0, 2.0) == 0);     // empty table value is left alone
    CHECK(scaled_progress_threshold(10, 0.5) == 10);   // below 1x is a no-op
    CHECK(scaled_progress_threshold(10, 1.0) == 10);
    CHECK(scaled_progress_threshold(10, 2.0) == 5);
    CHECK(scaled_progress_threshold(10, 5.0) == 2);
    CHECK(scaled_progress_threshold(500, 5.0) == 100); // 10 points becomes 10% instead of 2%
    CHECK(scaled_progress_threshold(3, 20.0) == 1);    // never collapse a threshold to zero
    CHECK(scaled_progress_threshold(100, 1.5) == 67);  // rounded, progress becomes 1.49x
}

void test_no_decay_config()
{
    section("no-decay feature config");
    RateConfig on{};
    const auto on_notes = parse_rate_config("[rates]\nhealth = 2\n[features]\nno_decay = true\n", on);
    CHECK(on_notes.empty());
    CHECK(on.no_decay);
    CHECK(on.global.health == 2.0);

    RateConfig off{};
    const auto off_notes = parse_rate_config("[features]\nno_decay = false\n", off);
    CHECK(off_notes.empty());
    CHECK(!off.no_decay);

    RateConfig defaults{};
    (void)parse_rate_config("[rates]\nhealth = 2\n", defaults);
    CHECK(!defaults.no_decay);

    RateConfig bad_value{};
    const auto bad_notes = parse_rate_config("[features]\nno_decay = maybe\n", bad_value);
    CHECK(!bad_value.no_decay);
    CHECK(!bad_notes.empty());

    RateConfig wrong_section{};
    const auto wrong_notes = parse_rate_config("[rates]\nno_decay = true\n", wrong_section);
    CHECK(!wrong_section.no_decay);
    CHECK(!wrong_notes.empty());
}

void test_training_progress_regressed()
{
    section("no-decay regression detection");
    // Normal progress: more points, a completed workout, or a level-up.
    CHECK(!training_progress_regressed(sv(1, 10, 0), sv(1, 20, 0)));
    CHECK(!training_progress_regressed(sv(1, 25, 0), sv(1, 0, 1))); // point bar rolled into a workout
    CHECK(!training_progress_regressed(sv(1, 0, 3), sv(2, 0, 0))); // level up
    CHECK(!training_progress_regressed(sv(1, 10, 1), sv(2, 0, 0)));
    // Inactivity decay: lost points, lost a workout, or lost a level.
    CHECK(training_progress_regressed(sv(1, 20, 0), sv(1, 10, 0)));
    CHECK(training_progress_regressed(sv(1, 0, 3), sv(1, 0, 2)));
    CHECK(training_progress_regressed(sv(1, 20, 1), sv(1, 0, 0)));
    CHECK(training_progress_regressed(sv(2, 0, 0), sv(1, 0, 2)));
}

// ---------------------------------------------------------------------------
// Rate parsing
// ---------------------------------------------------------------------------

void test_config_parsing()
{
    section("config parsing");

    RateConfig base{};
    const auto notes = parse_rate_config(
        "\xEF\xBB\xBF; comment\r\n"
        "[rates]\r\n"
        "health = 2\r\n"
        "stamina = 3.5 ; inline\r\n"
        "focus = 1.25\r\n"
        "[jason]\r\n"
        "health = 4\r\n"
        "[lucia]\r\n"
        "focus = 2\r\n",
        base);
    CHECK(notes.empty());
    CHECK(base.global.health == 2.0);
    CHECK(base.global.stamina == 3.5);
    CHECK(base.global.focus == 1.25);
    CHECK(base.jason.has_value());
    CHECK(base.jason->health == 4.0);
    CHECK(base.jason->stamina == 3.5);
    CHECK(base.jason->focus == 1.25);
    CHECK(base.lucia.has_value());
    CHECK(base.lucia->health == 2.0);
    CHECK(base.lucia->stamina == 3.5);
    CHECK(base.lucia->focus == 2.0);
    CHECK(base.rate_for(0, Skill::Strength) == 4.0);
    CHECK(base.rate_for(1, Skill::Strength) == 2.0);
    CHECK(base.rate_for(0, Skill::Cardio) == 3.5);
    CHECK(base.rate_for(1, Skill::Focus) == 2.0);

    RateConfig aliases{};
    const auto alias_notes = parse_rate_config("[rates]\nstrength = 2\ncardio = 3\n", aliases);
    CHECK(alias_notes.empty());
    CHECK(aliases.global.health == 2.0);
    CHECK(aliases.global.stamina == 3.0);
    CHECK(aliases.global.focus == 1.0);

    RateConfig clamped{};
    const auto clamp_notes = parse_rate_config("[rates]\nhealth = 0.5\nstamina = 99\nfocus = -3\n", clamped);
    CHECK(clamped.global.health == 1.0);
    CHECK(clamped.global.stamina == 20.0);
    CHECK(clamped.global.focus == 1.0);
    CHECK(clamp_notes.size() == 3);

    RateConfig bad{};
    const auto bad_notes = parse_rate_config("[rates]\nhealth = abc\nstamina = 2\n[unknown]\nx = 1\n", bad);
    CHECK(bad.global.health == 1.0);
    CHECK(bad.global.stamina == 2.0);
    CHECK(!bad_notes.empty());

    RateConfig defaults{};
    const char* default_text =
        "[rates]\r\nhealth = 1.0\r\nstamina = 1.0\r\nfocus = 1.0\r\n";
    const auto default_notes = parse_rate_config(default_text, defaults);
    CHECK(default_notes.empty());
    CHECK(!defaults.any_boost());

    RateConfig inc{};
    (void)parse_rate_config("[rates]\nhealth = 2\n", inc);
    CHECK(inc.any_boost());
}

// ---------------------------------------------------------------------------
// Pure tables
// ---------------------------------------------------------------------------

void test_tables()
{
    section("layout / tables");

    CHECK(highest_level_index(0, Skill::Strength) == 3);
    CHECK(highest_level_index(1, Skill::Strength) == 4);
    CHECK(highest_level_index(0, Skill::Cardio) == 3);
    CHECK(highest_level_index(0, Skill::Focus) == 3);
    CHECK(max_sessions(Skill::Strength) == 3);
    CHECK(max_sessions(Skill::Focus) == 0);
    CHECK(reward_steps(Skill::Strength, 0, 3) == 3);
    CHECK(reward_steps(Skill::Strength, 3, 4) == 0); // Lucia's special level
    CHECK(reward_steps(Skill::Cardio, 0, 4) == 3);
    CHECK(reward_steps(Skill::Focus, 0, 3) == 0);
    CHECK(body_type_for(0, 2) == 2);
    CHECK(body_type_for(1, 2) == 6);
    CHECK(body_type_for(4, 3) == 16);
    CHECK(muscle_rank_for_strength(0, 0) == 40);
    CHECK(muscle_rank_for_strength(0, 3) == 100);
    CHECK(muscle_rank_for_strength(1, 3) == 90);
    CHECK(muscle_rank_for_strength(1, 4) == 100);
    CHECK(is_allowed_value(0, Skill::Strength, sv(3, 40, 3)));
    CHECK(!is_allowed_value(0, Skill::Strength, sv(4, 0, 0)));
    CHECK(is_allowed_value(1, Skill::Strength, sv(4, 0, 2)));
    CHECK(!is_allowed_value(0, Skill::Focus, sv(0, 10, 1)));
    CHECK(!is_allowed_value(0, Skill::Cardio, sv(0, -1, 0)));
}

// ---------------------------------------------------------------------------
// Scaler
// ---------------------------------------------------------------------------

struct Observed {
    BoostPlan plan{};
    bool wrote = false;
};

Observed feed(Scaler& s, int who, Skill skill, SkillValue before_or_current, double rate, SkillValue observed)
{
    (void)before_or_current;
    Observed out{};
    out.plan = s.observe(who, skill, observed, rate);
    if (out.plan.write) {
        out.wrote = true;
        s.commit(who, skill, out.plan);
    }
    return out;
}

void test_scaler_basics()
{
    section("scaler: rate 1.0 and gains");

    Scaler s;
    s.baseline(0, Skill::Cardio, sv(0, 10, 1));
    auto p = feed(s, 0, Skill::Cardio, sv(0, 10, 1), 1.0, sv(0, 20, 2));
    CHECK(!p.plan.write);
    const auto& st = s.state(0, Skill::Cardio);
    CHECK(st.expected == sv(0, 20, 2));
    CHECK(st.session_credit == 0.0);
    CHECK(st.point_credit == 0.0);

    // Same value again: nothing.
    p = feed(s, 0, Skill::Cardio, sv(0, 20, 2), 2.0, sv(0, 20, 2));
    CHECK(!p.plan.write);

    // Focus: 10 points at 2.0 -> +10 extra points.
    s.reset();
    s.baseline(0, Skill::Focus, sv(0, 10));
    p = feed(s, 0, Skill::Focus, sv(0, 10), 2.0, sv(0, 20));
    CHECK(p.plan.write);
    CHECK(p.plan.target == sv(0, 30));
    CHECK(p.plan.extra_levels == 0);
    CHECK(p.plan.new_point_credit == 0.0);

    // The next game gain is measured from the value we wrote.
    p = feed(s, 0, Skill::Focus, sv(0, 30), 2.0, sv(0, 40));
    CHECK(p.plan.write);
    CHECK(p.plan.target == sv(0, 50));

    // Points over time at 3.0: +10 per event -> +30 target each time.
    s.reset();
    s.baseline(0, Skill::Focus, sv(0, 0));
    p = feed(s, 0, Skill::Focus, sv(0, 0), 3.0, sv(0, 10));
    CHECK(p.plan.write && p.plan.target == sv(0, 30));
    p = feed(s, 0, Skill::Focus, sv(0, 30), 3.0, sv(0, 40));
    CHECK(p.plan.write && p.plan.target == sv(0, 60));
    p = feed(s, 0, Skill::Focus, sv(0, 60), 3.0, sv(0, 70));
    CHECK(p.plan.write && p.plan.target == sv(0, 90));
}

void test_scaler_fractional_carry()
{
    section("scaler: fractional carry");

    // Focus at 1.5: +3 per game event -> +1.5 extra; credits alternate.
    Scaler s;
    s.baseline(0, Skill::Focus, sv(0, 0));
    auto p = feed(s, 0, Skill::Focus, sv(0, 0), 1.5, sv(0, 3));
    CHECK(p.plan.write && p.plan.target == sv(0, 4));
    CHECK(std::fabs(s.state(0, Skill::Focus).point_credit - 0.5) < 1e-9);
    p = feed(s, 0, Skill::Focus, sv(0, 4), 1.5, sv(0, 7));
    CHECK(p.plan.write && p.plan.target == sv(0, 9));
    CHECK(std::fabs(s.state(0, Skill::Focus).point_credit - 0.0) < 1e-9);
    p = feed(s, 0, Skill::Focus, sv(0, 9), 1.5, sv(0, 12));
    CHECK(p.plan.write && p.plan.target == sv(0, 13));
    CHECK(std::fabs(s.state(0, Skill::Focus).point_credit - 0.5) < 1e-9);

    // A gain too small to create a whole bonus point only accumulates credit.
    s.reset();
    s.baseline(0, Skill::Focus, sv(0, 0));
    p = feed(s, 0, Skill::Focus, sv(0, 0), 1.2, sv(0, 2)); // 2 * 0.2 = 0.4
    CHECK(!p.plan.write);
    CHECK(std::fabs(s.state(0, Skill::Focus).point_credit - 0.4) < 1e-9);
    CHECK(s.state(0, Skill::Focus).expected == sv(0, 2));
    p = feed(s, 0, Skill::Focus, sv(0, 2), 1.2, sv(0, 4)); // 0.4 + 0.4 = 0.8
    CHECK(!p.plan.write);
    CHECK(std::fabs(s.state(0, Skill::Focus).point_credit - 0.8) < 1e-9);
    p = feed(s, 0, Skill::Focus, sv(0, 4), 1.2, sv(0, 6)); // 0.8 + 0.4 = 1.2 -> +1
    CHECK(p.plan.write && p.plan.target == sv(0, 7));
    CHECK(std::fabs(s.state(0, Skill::Focus).point_credit - 0.2) < 1e-9);
}

void test_scaler_sessions()
{
    section("scaler: workouts and promotions");

    // Cardio at 2.0: one workout becomes two.
    Scaler s;
    s.baseline(0, Skill::Cardio, sv(0, 30, 0));
    auto p = feed(s, 0, Skill::Cardio, sv(0, 30, 0), 2.0, sv(0, 40, 1));
    CHECK(p.plan.write);
    CHECK(p.plan.target == sv(0, 50, 2));
    CHECK(p.plan.extra_levels == 0);

    // Second workout: sessions 2 + 1 game + 1 bonus = 4 units -> level up.
    p = feed(s, 0, Skill::Cardio, sv(0, 50, 2), 2.0, sv(0, 60, 3));
    CHECK(p.plan.write);
    CHECK(p.plan.target == sv(1, 0, 1));
    CHECK(p.plan.extra_levels == 1);

    // Third workout from the promoted state.
    p = feed(s, 0, Skill::Cardio, sv(1, 0, 1), 2.0, sv(1, 10, 2));
    CHECK(p.plan.write);
    CHECK(p.plan.target == sv(2, 0, 0));
    CHECK(p.plan.extra_levels == 1);

    // The game itself promotes (workouts 2 -> new level 0): its +1 unit is
    // still doubled, but the promotion reward is the game's, not ours.
    s.reset();
    s.baseline(0, Skill::Cardio, sv(0, 10, 2));
    p = feed(s, 0, Skill::Cardio, sv(0, 10, 2), 2.0, sv(1, 0, 0));
    CHECK(p.plan.write);
    CHECK(p.plan.target == sv(1, 0, 1));
    CHECK(p.plan.extra_levels == 0);

    // 3x: one workout normalizes straight into a promotion.
    s.reset();
    s.baseline(0, Skill::Strength, sv(0, 0, 0));
    p = feed(s, 0, Skill::Strength, sv(0, 0, 0), 3.0, sv(0, 10, 1));
    CHECK(p.plan.write);
    CHECK(p.plan.target == sv(1, 0, 0));
    CHECK(p.plan.extra_levels == 1);

    // 1.5x: one workout adds half a unit (carried) and half the points.
    s.reset();
    s.baseline(0, Skill::Strength, sv(0, 0, 0));
    p = feed(s, 0, Skill::Strength, sv(0, 0, 0), 1.5, sv(0, 5, 1));
    CHECK(p.plan.write && p.plan.target == sv(0, 7, 1));
    CHECK(std::fabs(s.state(0, Skill::Strength).session_credit - 0.5) < 1e-9);
    // The second workout's carried half unit completes the bonus session.
    p = feed(s, 0, Skill::Strength, sv(0, 7, 1), 1.5, sv(0, 12, 2));
    CHECK(p.plan.write && p.plan.target == sv(1, 0, 0));
    CHECK(p.plan.extra_levels == 1);

    // Max regular level: no more level-ups, points still scale.
    s.reset();
    s.baseline(0, Skill::Cardio, sv(3, 10, 2));
    p = feed(s, 0, Skill::Cardio, sv(3, 10, 2), 2.0, sv(3, 20, 3));
    CHECK(p.plan.write);
    CHECK(p.plan.target == sv(3, 30, 3));
    CHECK(p.plan.extra_levels == 0);

    // Lucia's special fifth Strength level accepts progress but never promotes.
    s.reset();
    s.baseline(1, Skill::Strength, sv(4, 0, 1));
    p = feed(s, 1, Skill::Strength, sv(4, 0, 1), 3.0, sv(4, 10, 2));
    CHECK(p.plan.write);
    CHECK(p.plan.target.level == 4);
    CHECK(p.plan.extra_levels == 0);
}

void test_scaler_losses_and_resets()
{
    section("scaler: losses, reloads and implausible jumps");

    Scaler s;
    s.baseline(0, Skill::Cardio, sv(1, 20, 2));
    auto p = feed(s, 0, Skill::Cardio, sv(1, 20, 2), 2.0, sv(0, 0, 0));
    CHECK(!p.plan.write);
    CHECK(s.state(0, Skill::Cardio).expected == sv(0, 0, 0));

    s.reset();
    s.baseline(0, Skill::Focus, sv(1, 50));
    p = feed(s, 0, Skill::Focus, sv(1, 50), 2.0, sv(1, 20));
    CHECK(!p.plan.write);
    CHECK(s.state(0, Skill::Focus).expected == sv(1, 20));

    // Invalid value from a torn/stale read: re-baseline, never write.
    s.reset();
    s.baseline(0, Skill::Strength, sv(0, 10, 1));
    p = feed(s, 0, Skill::Strength, sv(0, 10, 1), 2.0, sv(0, -5, 1));
    CHECK(!p.plan.write);
    CHECK(s.state(0, Skill::Strength).expected == sv(0, -5, 1));

    // A save load / scripted jump of more than a workout is not multiplied.
    s.reset();
    s.baseline(0, Skill::Cardio, sv(0, 0, 0));
    p = feed(s, 0, Skill::Cardio, sv(0, 0, 0), 2.0, sv(2, 0, 1));
    CHECK(!p.plan.write);
    CHECK(s.state(0, Skill::Cardio).expected == sv(2, 0, 1));

    // Declines at the same level are not gains.
    s.reset();
    s.baseline(0, Skill::Strength, sv(0, 50, 2));
    p = feed(s, 0, Skill::Strength, sv(0, 50, 2), 2.0, sv(0, 40, 1));
    CHECK(!p.plan.write);

    // First observation after a baseline is never boosted.
    s.reset();
    s.baseline(0, Skill::Strength, sv(0, 0, 0));
    p = feed(s, 0, Skill::Strength, sv(0, 0, 0), 2.0, sv(0, 0, 0));
    CHECK(!p.plan.write);
}

void test_scaler_focus_level_change()
{
    section("scaler: Focus level-up");

    // Focus has no workout counter; when the game promotes it we re-baseline
    // rather than invent a threshold.
    Scaler s;
    s.baseline(0, Skill::Focus, sv(0, 90));
    auto p = feed(s, 0, Skill::Focus, sv(0, 90), 2.0, sv(1, 0));
    CHECK(!p.plan.write);
    CHECK(s.state(0, Skill::Focus).expected == sv(1, 0));

    // Boosted Focus points are carried into the next game update.
    s.reset();
    s.baseline(0, Skill::Focus, sv(0, 40));
    p = feed(s, 0, Skill::Focus, sv(0, 40), 2.0, sv(0, 50));
    CHECK(p.plan.write && p.plan.target == sv(0, 60));
}

void test_scaler_retry()
{
    section("scaler: write retry");

    Scaler s;
    s.baseline(0, Skill::Focus, sv(0, 0));
    const BoostPlan first = s.observe(0, Skill::Focus, sv(0, 10), 2.0);
    CHECK(first.write && first.target == sv(0, 20));
    // Simulate a failed write: do not commit, observe the same value again.
    CHECK(s.state(0, Skill::Focus).expected == sv(0, 0));
    const BoostPlan second = s.observe(0, Skill::Focus, sv(0, 10), 2.0);
    CHECK(second.write && second.target == sv(0, 20));
    s.commit(0, Skill::Focus, second);
    CHECK(s.state(0, Skill::Focus).expected == sv(0, 20));
}

// ---------------------------------------------------------------------------
// Arena scanner against an in-memory fake story VM
// ---------------------------------------------------------------------------

struct FakeArena {
    std::vector<unsigned char> bytes;
    ArenaBounds bounds{};
    std::uintptr_t base = 0u;

    std::uintptr_t addr(std::size_t offset) const noexcept { return base + offset; }
};

bool fake_query(void* ctx, ArenaBounds& out) noexcept
{
    out = static_cast<FakeArena*>(ctx)->bounds;
    return out.valid();
}

bool fake_read(void* ctx, std::uintptr_t address, void* out, std::size_t size) noexcept
{
    auto* arena = static_cast<FakeArena*>(ctx);
    if (address < arena->base || out == nullptr)
        return false;
    const std::size_t offset = static_cast<std::size_t>(address - arena->base);
    if (offset > arena->bytes.size() || size > arena->bytes.size() - offset)
        return false;
    std::memcpy(out, arena->bytes.data() + offset, size);
    return true;
}

bool fake_replace(void* ctx, std::uintptr_t address, const void* before, const void* after, std::size_t size) noexcept
{
    auto* arena = static_cast<FakeArena*>(ctx);
    if (address < arena->base || before == nullptr || after == nullptr)
        return false;
    const std::size_t offset = static_cast<std::size_t>(address - arena->base);
    if (offset > arena->bytes.size() || size > arena->bytes.size() - offset)
        return false;
    if (std::memcmp(arena->bytes.data() + offset, before, size) != 0)
        return false;
    std::memcpy(arena->bytes.data() + offset, after, size);
    return true;
}

ArenaOps fake_ops(FakeArena& arena)
{
    ArenaOps ops{};
    ops.ctx = &arena;
    ops.query_arena = &fake_query;
    ops.read_bytes = &fake_read;
    ops.replace_bytes = &fake_replace;
    return ops;
}

struct FakeArenaBuilder {
    static constexpr std::size_t kArenaSize = 0x2000;
    static constexpr std::size_t kMapOffset = 0x40;
    static constexpr std::size_t kOwnersOffset = 0x200;
    static constexpr std::size_t kPhysiquesOffset = 0x400;

    static std::uintptr_t map_type() noexcept { return 0x20000000u; }

    static void write_at(std::vector<unsigned char>& bytes, std::size_t offset, const void* src, std::size_t size)
    {
        std::memcpy(bytes.data() + offset, src, size);
    }

    static FakeArena make()
    {
        FakeArena arena;
        arena.bytes.assign(kArenaSize, 0u);
        arena.base = 0x10000000u;
        arena.bounds = ArenaBounds{arena.base, kArenaSize, map_type()};

        MapHeader header{};
        header.type = map_type();
        header.count = 2u;
        header.capacity = 4u;
        header.stride = sizeof(MapEntry);
        write_at(arena.bytes, kMapOffset, &header, sizeof(header));

        for (int who = 0; who < 2; ++who) {
            const std::size_t owner_offset = kOwnersOffset + static_cast<std::size_t>(who) * 0x80;
            const std::size_t physique_offset = kPhysiquesOffset + static_cast<std::size_t>(who) * 0x80;

            Owner owner{};
            owner.character = kCharacterHashes[static_cast<std::size_t>(who)];
            owner.index = static_cast<std::uint32_t>(who);
            owner.scope = kScopeHashes[static_cast<std::size_t>(who)];
            owner.physique = arena.base + physique_offset;
            write_at(arena.bytes, owner_offset, &owner, sizeof(owner));

            MapEntry entry{};
            entry.key = kCharacterHashes[static_cast<std::size_t>(who)];
            entry.owner = arena.base + owner_offset;
            write_at(arena.bytes, kMapOffset + sizeof(MapHeader) + static_cast<std::size_t>(who) * sizeof(MapEntry),
                     &entry, sizeof(entry));

            Record record{};
            record.character = kCharacterHashes[static_cast<std::size_t>(who)];
            record.body = 4 * 0 + 1;
            record.weight = 1;
            record.strength = SkillValue{0, 0, 0};
            record.cardio = SkillValue{0, 30, 1};
            record.focus_level = 0;
            record.focus_points = 20;
            write_at(arena.bytes, physique_offset + sizeof(std::uintptr_t), &record, sizeof(record));
        }
        return arena;
    }
};

void test_scanner()
{
    section("arena scanner (fake story VM)");

    FakeArena arena = FakeArenaBuilder::make();
    ArenaOps ops = fake_ops(arena);
    ArenaScanner scanner;
    unsigned mask = 0u;
    for (int i = 0; i < 8; ++i)
        mask = scanner.poll(static_cast<double>(i) * 0.031, ops);
    CHECK(mask == 0x3u);
    CHECK(scanner.ready(0));
    CHECK(scanner.ready(1));

    SkillValue value{};
    CHECK(scanner.read_skill(0, Skill::Cardio, value, ops));
    CHECK(value == sv(0, 30, 1));
    CHECK(scanner.read_skill(1, Skill::Focus, value, ops));
    CHECK(value == sv(0, 20));

    // Points-only write (Cardio) keeps level/workouts.
    const WriteResult cardio_write = scanner.write_skill(0, Skill::Cardio, sv(0, 60, 1), ops);
    CHECK(cardio_write.ok);
    CHECK(cardio_write.level_changed == false);
    CHECK(scanner.read_skill(0, Skill::Cardio, value, ops));
    CHECK(value == sv(0, 60, 1));

    // Strength level change updates the presentation body type (4*level + weight).
    const WriteResult strength_write = scanner.write_skill(0, Skill::Strength, sv(1, 0, 0), ops);
    CHECK(strength_write.ok);
    CHECK(strength_write.level_changed);
    Record raw{};
    CHECK(fake_read(&arena, arena.base + FakeArenaBuilder::kPhysiquesOffset + sizeof(std::uintptr_t), &raw,
                    sizeof(raw)));
    CHECK(raw.body == 5); // 4 * 1 + weight tier 1
    CHECK(raw.strength == sv(1, 0, 0));

    // Out-of-range target is refused and leaves the record alone.
    const WriteResult bad = scanner.write_skill(0, Skill::Strength, sv(9, 0, 0), ops);
    CHECK(!bad.ok);

    // Corrupt the first record's character hash; the next poll must retire that
    // binding instead of writing through it.
    {
        const std::uint32_t wrong = 0xDEADBEEFu;
        FakeArenaBuilder::write_at(arena.bytes, FakeArenaBuilder::kPhysiquesOffset + sizeof(std::uintptr_t),
                                   &wrong, sizeof(wrong));
        (void)scanner.poll(1.0, ops);
        CHECK(!scanner.read_skill(0, Skill::Strength, value, ops));
    }

    // A second, independent arena is located from scratch after an arena change.
    FakeArena other = FakeArenaBuilder::make();
    ArenaOps other_ops = fake_ops(other);
    other.base = 0x13000000u;
    other.bounds.base = other.base;
    for (int who = 0; who < 2; ++who) {
        const std::size_t owner_offset = FakeArenaBuilder::kOwnersOffset + static_cast<std::size_t>(who) * 0x80;
        Owner owner{};
        CHECK(fake_read(&other, other.addr(owner_offset), &owner, sizeof(owner)));
        owner.physique = other.base + FakeArenaBuilder::kPhysiquesOffset + static_cast<std::size_t>(who) * 0x80;
        FakeArenaBuilder::write_at(other.bytes, owner_offset, &owner, sizeof(owner));
        const std::size_t entry_offset =
            FakeArenaBuilder::kMapOffset + sizeof(MapHeader) + static_cast<std::size_t>(who) * sizeof(MapEntry);
        MapEntry entry{};
        entry.key = kCharacterHashes[static_cast<std::size_t>(who)];
        entry.owner = other.addr(owner_offset);
        FakeArenaBuilder::write_at(other.bytes, entry_offset, &entry, sizeof(entry));
    }
    ArenaScanner scanner2;
    CHECK(scanner2.poll(0.0, other_ops) == 0x3u);
    CHECK(scanner2.ready(0));
    CHECK(scanner2.read_skill(1, Skill::Focus, value, other_ops));
    CHECK(value == sv(0, 20));
}

} // namespace

int main()
{
    test_threshold_scaling();
    test_no_decay_config();
    test_training_progress_regressed();
    test_config_parsing();
    test_tables();
    test_scaler_basics();
    test_scaler_fractional_carry();
    test_scaler_sessions();
    test_scaler_losses_and_resets();
    test_scaler_focus_level_change();
    test_scaler_retry();
    test_scanner();

    std::printf("\n%d checks, %d failure(s)\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
