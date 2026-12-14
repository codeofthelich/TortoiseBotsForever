// #18 damage parity bench: pure tally, boss-armour, unkillable-hit and `[BENCH]` log/chat formatting helpers.
// No core header; tested standalone by forever/tools/test_bench_pure.cpp.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace TortoiseBots
{
namespace bench
{
constexpr std::uint32_t kDefaultSeconds = 60;
constexpr std::uint32_t kMinSeconds = 10;
constexpr std::uint32_t kMaxSeconds = 600;
constexpr std::uint32_t kDefaultLevel = 63;
constexpr std::uint32_t kBossArmorLevel63 = 3731;
constexpr std::uint64_t kDummyMinMaxHealth = 10000000ull;

// Forever training dummy candidates in preference order (Boss Dummy first, then Dummy, then Classic dummies).
inline constexpr std::uint32_t kDummyEntryCandidates[] = { 177469u, 176443u, 4952u, 16211u };

enum class Outcome : std::uint8_t { Running, Done, Died, Won, Gone };

inline char const* OutcomeName(Outcome o)
{
    switch (o)
    {
        case Outcome::Done: return "done";
        case Outcome::Died: return "died";
        case Outcome::Won:  return "won";
        case Outcome::Gone: return "gone";
        default:            return "running";
    }
}

inline Outcome JudgeBench(bool botDead, int mobsAlive, std::uint32_t elapsedMs, std::uint32_t durationMs)
{
    if (botDead)
        return Outcome::Died;
    if (mobsAlive <= 0)
        return Outcome::Won;
    if (elapsedMs >= durationMs)
        return Outcome::Done;
    return Outcome::Running;
}

// Classic raid-boss armour for `level`: 3731 at level 63, scaled proportionally for lower or higher levels.
inline std::uint32_t BossArmorForLevel(std::uint32_t level)
{
    if (level == 0)
        return 1;
    std::uint64_t const scaled = (std::uint64_t(kBossArmorLevel63) * level + 31u) / 63u;
    return scaled == 0 ? 1u : std::uint32_t(scaled);
}

struct UnkillableHitResult
{
    bool setHealth = false;
    std::uint64_t newHealth = 0;
    std::uint32_t clampedDamage = 0;
};

// Keeps a dummy creature alive and below 100 % health (so CombatStuckTrigger's standoff-unhurt check stays false):
// when a hit would kill the dummy or drop it under 20 % health, resets health to 90 % of max and clamps the core's
// pending subtraction below that restored health. Callers still tally the full unclamped `incomingDamage`.
inline UnkillableHitResult ResolveUnkillableHit(std::uint64_t currentHp, std::uint64_t maxHp, std::uint32_t incomingDamage)
{
    UnkillableHitResult res;
    if (maxHp <= 1)
    {
        res.setHealth = true;
        res.newHealth = 1;
        res.clampedDamage = 0;
        return res;
    }
    std::uint64_t const restoreHp = std::max<std::uint64_t>(1, (maxHp * 9ull) / 10ull);
    bool const wouldKill = std::uint64_t(incomingDamage) >= currentHp;
    bool const lowAfterHit = !wouldKill && (currentHp - std::uint64_t(incomingDamage)) * 5ull < maxHp;
    if (wouldKill || lowAfterHit)
    {
        res.setHealth = true;
        res.newHealth = restoreHp;
        res.clampedDamage = std::uint64_t(incomingDamage) >= restoreHp
            ? std::uint32_t(restoreHp - 1ull)
            : incomingDamage;
        return res;
    }
    res.clampedDamage = incomingDamage;
    return res;
}

inline std::string UnderscoreName(std::string_view name)
{
    if (name.empty())
        return "melee";
    std::string out(name);
    for (char& c : out)
        if (c == ' ' || c == '\t')
            c = '_';
    return out;
}

inline std::string FormatFixed1(double value)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", value);
    return std::string(buf);
}

struct SpellKey
{
    std::uint32_t spellId = 0;
    bool isPet = false;

    bool operator<(SpellKey const& other) const
    {
        if (spellId != other.spellId)
            return spellId < other.spellId;
        return isPet < other.isPet;
    }
};

struct SpellRow
{
    std::uint32_t spellId = 0;
    std::string name;
    bool isPet = false;
    std::uint32_t casts = 0;
    std::uint32_t hits = 0;
    std::uint32_t crits = 0;
    std::uint32_t misses = 0;
    std::uint64_t damage = 0;
};

class BenchTally
{
public:
    void RecordCast(std::uint32_t spellId, std::string_view name, bool isPet = false)
    {
        SpellRow& row = Entry(spellId, name, isPet);
        ++row.casts;
        ++totalCasts_;
    }

    void RecordDamage(std::uint32_t spellId, std::string_view name, std::uint32_t damage,
        bool isPet = false, bool isCrit = false)
    {
        SpellRow& row = Entry(spellId, name, isPet);
        ++row.hits;
        if (isCrit)
        {
            ++row.crits;
            ++totalCrits_;
        }
        row.damage += damage;
        ++totalHits_;
        totalDamage_ += damage;
        if (isPet)
            petDamage_ += damage;
    }

    void RecordMiss(std::uint32_t spellId, std::string_view name, bool isPet = false)
    {
        SpellRow& row = Entry(spellId, name, isPet);
        ++row.misses;
        ++totalMisses_;
    }

    void BeginMana(std::uint32_t mana)
    {
        manaInit_ = true;
        manaStart_ = mana;
        manaPrev_ = mana;
        manaEnd_ = mana;
        manaSpent_ = 0;
        manaRegen_ = 0;
    }

    void SampleMana(std::uint32_t mana)
    {
        if (!manaInit_)
        {
            BeginMana(mana);
            return;
        }
        if (mana > manaPrev_)
            manaRegen_ += mana - manaPrev_;
        else if (mana < manaPrev_)
            manaSpent_ += manaPrev_ - mana;
        manaPrev_ = mana;
        manaEnd_ = mana;
    }

    std::vector<SpellRow> SortedRows() const
    {
        std::vector<SpellRow> out;
        out.reserve(rows_.size());
        for (auto const& kv : rows_)
            out.push_back(kv.second);
        std::sort(out.begin(), out.end(), [](SpellRow const& a, SpellRow const& b)
        {
            if (a.damage != b.damage)
                return a.damage > b.damage;
            if (a.casts != b.casts)
                return a.casts > b.casts;
            if (a.isPet != b.isPet)
                return !a.isPet;
            return a.spellId < b.spellId;
        });
        return out;
    }

    std::uint64_t TotalDamage() const { return totalDamage_; }
    std::uint64_t PetDamage() const { return petDamage_; }
    std::uint64_t BotDamage() const { return totalDamage_ >= petDamage_ ? totalDamage_ - petDamage_ : 0; }
    std::uint32_t TotalCasts() const { return totalCasts_; }
    std::uint32_t TotalHits() const { return totalHits_; }
    std::uint32_t TotalCrits() const { return totalCrits_; }
    std::uint32_t TotalMisses() const { return totalMisses_; }
    std::uint64_t ManaSpent() const { return manaSpent_; }
    std::uint64_t ManaRegen() const { return manaRegen_; }
    std::uint32_t ManaStart() const { return manaStart_; }
    std::uint32_t ManaEnd() const { return manaEnd_; }
    std::size_t SpellCount() const { return rows_.size(); }

private:
    SpellRow& Entry(std::uint32_t spellId, std::string_view name, bool isPet)
    {
        SpellKey const key{ spellId, isPet };
        auto it = rows_.find(key);
        if (it != rows_.end())
        {
            if (it->second.name.empty() && !name.empty())
                it->second.name = UnderscoreName(name);
            return it->second;
        }
        SpellRow row;
        row.spellId = spellId;
        row.isPet = isPet;
        if (spellId == 0 && name.empty())
            row.name = isPet ? "pet_melee" : "melee";
        else
            row.name = UnderscoreName(name);
        return rows_.emplace(key, std::move(row)).first->second;
    }

    std::map<SpellKey, SpellRow> rows_;
    std::uint64_t totalDamage_ = 0;
    std::uint64_t petDamage_ = 0;
    std::uint32_t totalCasts_ = 0;
    std::uint32_t totalHits_ = 0;
    std::uint32_t totalCrits_ = 0;
    std::uint32_t totalMisses_ = 0;
    bool manaInit_ = false;
    std::uint32_t manaStart_ = 0;
    std::uint32_t manaPrev_ = 0;
    std::uint32_t manaEnd_ = 0;
    std::uint64_t manaSpent_ = 0;
    std::uint64_t manaRegen_ = 0;
};

struct ResultMeta
{
    std::string botName;
    std::uint32_t classId = 0;
    std::uint32_t level = 0;
    std::uint32_t entry = 0;
    std::string mobName;
    std::uint32_t mobLevel = 0;
    std::uint32_t armor = 0;
    bool fightBack = false;
    Outcome outcome = Outcome::Done;
    double secs = 0.0;
    bool pet = false;
    std::string kit;
    int slot = -1;
};

inline double ComputeDps(std::uint64_t damage, double secs)
{
    return secs > 0.0 ? double(damage) / secs : 0.0;
}

inline double ComputeSharePct(std::uint64_t part, std::uint64_t total)
{
    return total > 0 ? (double(part) * 100.0) / double(total) : 0.0;
}

inline std::string FormatResultLine(ResultMeta const& meta, BenchTally const& tally)
{
    double const dps = ComputeDps(tally.TotalDamage(), meta.secs);
    return "[BENCH] result"
        " bot=" + UnderscoreName(meta.botName) +
        " class=" + std::to_string(meta.classId) +
        " level=" + std::to_string(meta.level) +
        " entry=" + std::to_string(meta.entry) +
        " mob=" + UnderscoreName(meta.mobName) +
        " moblevel=" + std::to_string(meta.mobLevel) +
        " armor=" + std::to_string(meta.armor) +
        " fightback=" + (meta.fightBack ? "1" : "0") +
        " outcome=" + OutcomeName(meta.outcome) +
        " secs=" + FormatFixed1(meta.secs) +
        " dmg=" + std::to_string(tally.TotalDamage()) +
        " dps=" + FormatFixed1(dps) +
        " petdmg=" + std::to_string(tally.PetDamage()) +
        " casts=" + std::to_string(tally.TotalCasts()) +
        " hits=" + std::to_string(tally.TotalHits()) +
        " crits=" + std::to_string(tally.TotalCrits()) +
        " misses=" + std::to_string(tally.TotalMisses()) +
        " mana_spent=" + std::to_string(tally.ManaSpent()) +
        " mana_regen=" + std::to_string(tally.ManaRegen()) +
        " mana_start=" + std::to_string(tally.ManaStart()) +
        " mana_end=" + std::to_string(tally.ManaEnd()) +
        " spells=" + std::to_string(tally.SpellCount()) +
        " pet=" + (meta.pet ? "1" : "0") +
        " kit=" + meta.kit +
        " slot=" + std::to_string(meta.slot);
}

inline std::string FormatSpellLine(std::string_view botName, SpellRow const& row, double secs, std::uint64_t totalDamage)
{
    double const dps = ComputeDps(row.damage, secs);
    double const share = ComputeSharePct(row.damage, totalDamage);
    return "[BENCH] spell"
        " bot=" + UnderscoreName(botName) +
        " spell=" + std::to_string(row.spellId) +
        " name=" + (row.name.empty() ? (row.isPet ? std::string("pet_melee") : std::string("melee")) : row.name) +
        " pet=" + (row.isPet ? "1" : "0") +
        " casts=" + std::to_string(row.casts) +
        " hits=" + std::to_string(row.hits) +
        " crits=" + std::to_string(row.crits) +
        " misses=" + std::to_string(row.misses) +
        " dmg=" + std::to_string(row.damage) +
        " dps=" + FormatFixed1(dps) +
        " share=" + FormatFixed1(share);
}

inline std::string FormatChatSummary(ResultMeta const& meta, BenchTally const& tally)
{
    std::vector<SpellRow> const rows = tally.SortedRows();
    std::string top;
    std::size_t shown = 0;
    for (SpellRow const& r : rows)
    {
        if (r.damage == 0 && shown > 0)
            continue;
        if (shown >= 3)
            break;
        if (!top.empty())
            top += ", ";
        top += (r.name.empty() ? "melee" : r.name) + " " +
            FormatFixed1(ComputeSharePct(r.damage, tally.TotalDamage())) + "%";
        ++shown;
    }
    std::string out = "TortoiseBots: bench " + meta.botName + " vs " + meta.mobName +
        "(L" + std::to_string(meta.mobLevel) + ", armor=" + std::to_string(meta.armor) + ") " +
        FormatFixed1(meta.secs) + "s [" + OutcomeName(meta.outcome) + "]: " +
        std::to_string(tally.TotalDamage()) + " dmg (" +
        FormatFixed1(ComputeDps(tally.TotalDamage(), meta.secs)) + " dps), mana spent=" +
        std::to_string(tally.ManaSpent()) + " regen=" + std::to_string(tally.ManaRegen());
    if (!top.empty())
        out += "; top: " + top;
    return out;
}
} // namespace bench
} // namespace TortoiseBots
