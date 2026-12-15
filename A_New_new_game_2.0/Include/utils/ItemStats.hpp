/**
 * @file ItemStats.hpp
 * @brief Item stats: what each stat is, how items roll them, and the ship's
 *        numbers with a given set of gear (for the STATS panel and comparisons).
 *
 * ============================================================================
 * ONE DIRECTION FOR EVERY STAT
 * ============================================================================
 * Every rolled stat is "higher is better". A reduction is stored as a CUT:
 * the sheet's "Dash cost x0.95" is dash_cost_cut +5, "Turbo drain x1.30" is
 * turbo_drain_cut -30. So a negative number is always a downside, and the
 * rarity scale can treat every stat the same way:
 *     upside   x scale   (a purple item's bonus is bigger)
 *     downside / scale   (and its drawback smaller)
 * Two deflector properties (regen delay, break recovery) are plain seconds
 * where lower is better; they scale the other way and are flagged.
 *
 * 6.8 RARITY (Design 6.8 §1): catalogue numbers are written at GREY, the
 * stock level, so a Grey item is never worse than stock. Each tier has two
 * scales: MAIN (damage, HP, capacity...) and SECONDARY (fire rate, speed,
 * range, regen, timings: half the step). A DOWNSIDE never scales.
 * Bonus stats come only from the item's own slot pool (items.lua bonus_pools).
 *
 * ============================================================================
 * WHERE THE NUMBERS COME FROM
 * ============================================================================
 *   items.lua  items[k].stats   the item's own stats, written at Blue (or at
 *                               the tier in `stats_at`, e.g. Rakshari at Red)
 *              items[k].family  a rig family: rolls 2 stats from rig_stats
 *              rig_stats        every rig stat with its range per tier
 *              rarity[i].bonus  extra stats a Red / Purple item rolls
 *
 * The numbers here are what the item WOULD do. They go live, system by system,
 * in the stages after 6.1 (Plating/Deflector/Core, then Rigs).
 *
 * @author Oleg Ivakhiv
 * @version 1.0 (Stage 6.1)
 */

#pragma once

#include <SFML/Graphics.hpp>
#include <sol/sol.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace inv {

    enum Stat : std::uint8_t {
        S_HULL, S_RESIST, S_MELEE, S_THORNS,
        S_SHIELD_CAP, S_SHIELD_REGEN, S_SHIELD_DELAY, S_SHIELD_BREAK,
        S_SHIELD_CAP_PCT, S_SHIELD_REGEN_PCT, S_SHIELD_DELAY_CUT,
        S_THRUST, S_TURBO_POWER, S_TURBO_DRAIN_CUT, S_ENERGY, S_ENERGY_PCT, S_REGEN, S_DASH_COST_CUT,
        S_DASH_DIST, S_IFRAMES, S_WEAPON_ENERGY_CUT,
        S_PLASMA_DMG, S_FIRE_RATE, S_PROJ_SPEED, S_RIFT_DMG, S_RIFT_CHARGE_CUT, S_RIFT_RADIUS,
        S_HEAT_CAP, S_COOLING, S_VENT_WINDOW, S_OVERDRIVE,
        S_TURN, S_POISE, S_STAGGER_CUT, S_PARRY_WINDOW, S_PARRY_REFLECT,
        S_KINETIC, S_RAM_BASH, S_MAGNET, S_SCRAP_GAIN, S_LOAD_CAP, S_CARGO,
        // 6.8: the slot pools' new stats
        S_RANGE, S_HEAT_CUT, S_COOLDOWN_CUT, S_SHIELD_BREAK_CUT,
        S_COUNT
    };

    enum class Unit : std::uint8_t { Pct, Flat, Sec, PerSec };

    struct StatInfo {
        const char* key;      ///< items.lua name
        const char* name;     ///< on screen
        Unit unit;
        bool lowerBetter;     ///< only the two deflector timings
        bool shield;          ///< rolls as a bonus only on Deflectors / Ward Tuners
    };

    inline const StatInfo& statInfo(int s) {
        static const StatInfo T[S_COUNT] = {
            { "hull", "MAX HULL", Unit::Pct, false, false },
            { "resist", "RESISTANCE", Unit::Pct, false, false },
            { "melee", "MELEE DAMAGE", Unit::Pct, false, false },
            { "thorns", "THORNS", Unit::Pct, false, false },
            { "shield_cap", "SHIELD", Unit::Flat, false, true },
            { "shield_regen", "SHIELD REGEN", Unit::PerSec, false, true },
            { "shield_delay", "REGEN DELAY", Unit::Sec, true, true },
            { "shield_break", "BREAK RECOVERY", Unit::Sec, true, true },
            { "shield_cap_pct", "SHIELD CAPACITY", Unit::Pct, false, true },
            { "shield_regen_pct", "SHIELD REGEN", Unit::Pct, false, true },
            { "shield_delay_cut", "SHIELD DELAY CUT", Unit::Pct, false, true },
            { "thrust", "THRUST", Unit::Pct, false, false },
            { "turbo_power", "TURBO POWER", Unit::Pct, false, false },
            { "turbo_drain_cut", "TURBO DRAIN CUT", Unit::Pct, false, false },
            { "energy", "ENERGY POOL", Unit::Flat, false, false },
            { "energy_pct", "ENERGY POOL", Unit::Pct, false, false },
            { "regen", "ENERGY REGEN", Unit::Pct, false, false },
            { "dash_cost_cut", "DASH COST CUT", Unit::Pct, false, false },
            { "dash_dist", "DASH DISTANCE", Unit::Pct, false, false },
            { "iframes", "DASH I-FRAMES", Unit::Pct, false, false },
            { "weapon_energy_cut", "WEAPON ENERGY CUT", Unit::Pct, false, false },
            { "plasma_dmg", "PRIMARY DAMAGE", Unit::Pct, false, false },
            { "fire_rate", "FIRE RATE", Unit::Pct, false, false },
            { "proj_speed", "BOLT SPEED", Unit::Pct, false, false },
            { "rift_dmg", "HEAVY DAMAGE", Unit::Pct, false, false },
            { "rift_charge_cut", "HEAVY CHARGE CUT", Unit::Pct, false, false },
            { "rift_radius", "BLAST RADIUS", Unit::Pct, false, false },
            { "heat_cap", "HEAT CAPACITY", Unit::Pct, false, false },
            { "cooling", "COOLING", Unit::Pct, false, false },
            { "vent_window", "VENT WINDOW", Unit::Pct, false, false },
            { "overdrive", "OVERDRIVE", Unit::Sec, false, false },
            { "turn", "TURN RATE", Unit::Pct, false, false },
            { "poise", "POISE", Unit::Pct, false, false },
            { "stagger_cut", "STAGGER CUT", Unit::Pct, false, false },
            { "parry_window", "PARRY WINDOW", Unit::Pct, false, false },
            { "parry_reflect", "PARRY REFLECT", Unit::Pct, false, false },
            { "kinetic", "KINETIC DAMAGE", Unit::Pct, false, false },
            { "ram_bash", "RAM & BASH DAMAGE", Unit::Pct, false, false },
            { "magnet", "MAGNET RADIUS", Unit::Pct, false, false },
            { "scrap_gain", "SCRAP GAIN", Unit::Pct, false, false },
            { "load_cap", "LOAD CAPACITY", Unit::Pct, false, false },
            { "cargo", "CARGO SLOTS", Unit::Flat, false, false },
            { "range", "RANGE", Unit::Pct, false, false },
            { "heat_cut", "WEAPON HEAT CUT", Unit::Pct, false, false },
            { "cooldown_cut", "HEAVY COOLDOWN CUT", Unit::Pct, false, false },
            { "shield_break_cut", "BREAK RECOVERY CUT", Unit::Pct, false, true },
        };
        return T[std::clamp(s, 0, S_COUNT - 1)];
    }

    inline int statFromKey(const std::string& k) {
        for (int s = 0; s < S_COUNT; ++s) if (k == statInfo(s).key) return s;
        return -1;
    }

    /// "+12%", "-20", "+0.4 S", "6.0/S"
    inline std::string fmtRoll(int s, float v, bool sign = true) {
        const StatInfo& in = statInfo(s);
        char b[32];
        const bool whole = std::fabs(v - std::round(v)) < 0.05f;
        switch (in.unit) {
        case Unit::Pct:    std::snprintf(b, sizeof b, sign ? "%+.0f%%" : "%.0f%%", v); break;
        case Unit::Flat:   std::snprintf(b, sizeof b, sign ? (whole ? "%+.0f" : "%+.1f") : (whole ? "%.0f" : "%.1f"), v); break;
        case Unit::Sec:    std::snprintf(b, sizeof b, sign && !in.lowerBetter ? "%+.1f S" : "%.1f S", v); break;
        case Unit::PerSec: std::snprintf(b, sizeof b, "%.1f/S", v); break;
        }
        return b;
    }

    /// One stat an item definition carries: a range at a reference tier.
    struct StatSpec { std::uint8_t stat = 0; float lo = 0.f, hi = 0.f; };

    /// One rolled stat on an item.
    struct Roll {
        std::uint8_t stat = 0;
        bool  bonus = false;   ///< from the Red / Purple bonus roll
        float value = 0.f;
        float lo = 0.f, hi = 0.f;   ///< the range it rolled in (for the quality bar)
    };
    inline constexpr int MAX_ROLLS = 10;   // 7 own (Interceptor Core) + 3 bonus (Purple), 6.8

    /// rig_stats: a stat's family and its range at each tier.
    struct RigStat { std::uint8_t stat = 0; std::string family; std::array<float, 5> lo{}, hi{}; };

    /// MAIN stats take a tier's full scale; everything else (rates, speeds,
    /// regen, timings) the SECONDARY one, half the step (6.8).
    inline bool isMainStat(int s) {
        switch (s) {
        case S_HULL: case S_RESIST: case S_MELEE: case S_THORNS: case S_SHIELD_CAP: case S_SHIELD_CAP_PCT:
        case S_ENERGY: case S_ENERGY_PCT: case S_PLASMA_DMG: case S_RIFT_DMG: case S_KINETIC: case S_RAM_BASH:
        case S_POISE: case S_HEAT_CAP: return true;
        default: return false;
        }
    }

    /// Scale a value written at one tier to another (k = the ratio of the two
    /// tiers' scales). Lower-is-better timings get shorter; a downside (a
    /// negative roll) never scales (6.8).
    inline float scaleTo(float v, float scaleFrom, float scaleTo, bool lowerBetter) {
        const float k = scaleTo / std::max(0.01f, scaleFrom);
        if (lowerBetter) return v / k;
        return v >= 0.f ? v * k : v;
    }

    // ========================================================================
    // THE SHIP'S NUMBERS WITH A SET OF GEAR
    // ========================================================================

    /// Sum of every fitted roll, per stat.
    using Totals = std::array<float, S_COUNT>;

    /// What the frame gives before any gear (filled by the screen from the
    /// player's kit and the Lua tables).
    struct ShipBase {
        float hp = 100, classDR = 0, poise = 80, energy = 100, regen = 20, turboPower = 2.5f, turboDrain = 40, dashCost = 15;
        float heatCap = 100, cooling = 34, vent = 50, overdrive = 4;
        float plasmaDmg = 25, interval = 0.2f, boltSpeed = 800, shotEnergy = 6, range = 1200;
        float riftDmg = 130, riftCharge = 0.5f, riftRadius = 150, riftCooldown = 2.f;
        float dashDist = 250, dashDur = 0.21f, iframes = 0.2f, parry = 0.3f, agility = 1, turn = 1;
        float magnet = 150, capacity = 40, cargo = 18, load = 0;
        int   barrels = 1;
        float loadThrust = 1.f;
        bool  heldPrimary = false;   ///< flame / beam: per-second numbers
        bool  hasShield = false;
        float shieldCap = 0, shieldRegen = 0, shieldDelay = 0, shieldBreak = 0;
    };

    struct StatLine {
        const char* section;
        const char* name;
        float value;
        int   fmt;          ///< 0 int, 1 one decimal, 2 two decimals, 3 %, 4 seconds, 5 px, 6 /s, 7 xN
        bool  higherBetter;
        bool  live;         ///< false: the gear part of this number isn't in flight yet (6.4: thorns only)
    };

    inline std::string fmtLine(const StatLine& l, float v) {
        char b[32];
        switch (l.fmt) {
        case 0: std::snprintf(b, sizeof b, "%.0f", v); break;
        case 1: std::snprintf(b, sizeof b, "%.1f", v); break;
        case 2: std::snprintf(b, sizeof b, "%.2f", v); break;
        case 3: std::snprintf(b, sizeof b, "%.0f%%", v); break;
        case 4: std::snprintf(b, sizeof b, "%.2f S", v); break;
        case 5:
            if (v >= 1e5f) return "ENDLESS";   // 7.2: a ballistic Primary
            std::snprintf(b, sizeof b, "%.0f PX", v); break;
        case 6: std::snprintf(b, sizeof b, "%.1f/S", v); break;
        default: std::snprintf(b, sizeof b, "x%.2f", v); break;
        }
        return b;
    }
    inline std::string fmtDelta(const StatLine& l, float d) {
        char b[32];
        if (l.fmt == 5 && std::fabs(d) >= 5e4f) return d > 0.f ? "ENDLESS" : "LIMITED";   // 7.2
        switch (l.fmt) {
        case 0: case 5: std::snprintf(b, sizeof b, "%+.0f", d); break;
        case 1: case 6: std::snprintf(b, sizeof b, "%+.1f", d); break;
        case 3: std::snprintf(b, sizeof b, "%+.0f%%", d); break;
        case 4: std::snprintf(b, sizeof b, "%+.2f", d); break;
        default: std::snprintf(b, sizeof b, "%+.2f", d); break;
        }
        return b;
    }

    /// The STATS panel's rows. Same order for any gear, so two calls compare
    /// row by row.
    inline std::vector<StatLine> shipStats(const ShipBase& b, const Totals& t) {
        const auto P = [&](int s) { return 1.f + t[s] / 100.f; };
        const auto C = [&](int s) { return std::max(0.05f, 1.f - t[s] / 100.f); };   // a cut
        std::vector<StatLine> v;
        v.reserve(40);
        const float resist = std::min(0.45f, 1.f - (1.f - b.classDR) * (1.f - std::max(0.f, t[S_RESIST]) / 100.f));
        v.push_back({ "HULL & SHIELD", "MAX HULL", b.hp * P(S_HULL), 0, true, true });
        v.push_back({ "HULL & SHIELD", "RESISTANCE", resist * 100.f, 3, true, true });
        const float scap = (b.hasShield ? b.shieldCap : 0.f) * P(S_SHIELD_CAP_PCT);
        v.push_back({ "HULL & SHIELD", "SHIELD", scap, 0, true, true });
        v.push_back({ "HULL & SHIELD", "SHIELD REGEN", (b.hasShield ? b.shieldRegen : 0.f) * P(S_SHIELD_REGEN_PCT), 6, true, true });
        v.push_back({ "HULL & SHIELD", "POISE", b.poise * P(S_POISE), 0, true, true });
        v.push_back({ "HULL & SHIELD", "MELEE DAMAGE", t[S_MELEE] + t[S_RAM_BASH], 3, true, true });
        v.push_back({ "HULL & SHIELD", "THORNS", t[S_THORNS], 3, true, true });

        v.push_back({ "ENERGY", "POOL", (b.energy + t[S_ENERGY]) * P(S_ENERGY_PCT), 0, true, true });
        v.push_back({ "ENERGY", "REGEN", b.regen * P(S_REGEN), 6, true, true });
        v.push_back({ "ENERGY", "TURBO POWER", b.turboPower * P(S_TURBO_POWER), 7, true, true });
        v.push_back({ "ENERGY", "TURBO DRAIN", b.turboDrain * C(S_TURBO_DRAIN_CUT), 6, false, true });
        v.push_back({ "ENERGY", "DASH COST", b.dashCost * C(S_DASH_COST_CUT), 0, false, true });

        v.push_back({ "HEAT", "CAPACITY", b.heatCap * P(S_HEAT_CAP), 0, true, true });
        v.push_back({ "HEAT", "COOLING", b.cooling * P(S_COOLING), 6, true, true });
        v.push_back({ "HEAT", "VENT WINDOW", 100.f * P(S_VENT_WINDOW), 3, true, true });
        v.push_back({ "HEAT", "OVERDRIVE", b.overdrive + t[S_OVERDRIVE], 4, true, true });

        // 6.5: the active Primary's own numbers (InventoryScreen::weaponOf).
        // Held weapons (flame, beam) read per second; 0 speed = instant.
        v.push_back({ "PRIMARY", b.heldPrimary ? "DAMAGE / S" : "DAMAGE", b.plasmaDmg * P(S_PLASMA_DMG), 1, true, true });
        v.push_back({ "PRIMARY", "INTERVAL", b.heldPrimary ? b.interval : b.interval / std::max(0.1f, P(S_FIRE_RATE)), 4, false, true });
        v.push_back({ "PRIMARY", "BOLT SPEED", b.boltSpeed * P(S_PROJ_SPEED), 0, true, true });
        v.push_back({ "PRIMARY", "RANGE", b.range * P(S_RANGE) * (b.boltSpeed > 0.f ? P(S_PROJ_SPEED) : 1.f), 5, true, true });
        v.push_back({ "PRIMARY", b.heldPrimary ? "ENERGY / S" : "ENERGY / SHOT", b.shotEnergy * C(S_WEAPON_ENERGY_CUT), 1, false, true });

        // 6.6: the active Heavy's own numbers (InventoryScreen::heavyOf).
        v.push_back({ "HEAVY", "DAMAGE", b.riftDmg * P(S_RIFT_DMG), 0, true, true });
        v.push_back({ "HEAVY", "CHARGE TIME", b.riftCharge * C(S_RIFT_CHARGE_CUT), 4, false, true });
        v.push_back({ "HEAVY", "BLAST RADIUS", b.riftRadius * P(S_RIFT_RADIUS), 5, true, true });
        v.push_back({ "HEAVY", "COOLDOWN", b.riftCooldown * C(S_COOLDOWN_CUT), 4, false, true });

        v.push_back({ "FLIGHT & DEFENCE", "THRUST", P(S_THRUST) * b.loadThrust, 7, true, true });
        v.push_back({ "FLIGHT & DEFENCE", "TURN RATE", b.turn * P(S_TURN), 7, true, true });
        v.push_back({ "FLIGHT & DEFENCE", "DASH", b.dashDist * P(S_DASH_DIST), 5, true, true });
        v.push_back({ "FLIGHT & DEFENCE", "DASH I-FRAMES", b.iframes * P(S_IFRAMES), 4, true, true });
        v.push_back({ "FLIGHT & DEFENCE", "PARRY WINDOW", b.parry * P(S_PARRY_WINDOW), 4, true, true });
        v.push_back({ "FLIGHT & DEFENCE", "PARRY REFLECT", 100.f * P(S_PARRY_REFLECT), 3, true, true });
        v.push_back({ "FLIGHT & DEFENCE", "KINETIC DAMAGE", 100.f * P(S_KINETIC), 3, true, true });
        v.push_back({ "FLIGHT & DEFENCE", "STAGGER TIME", 100.f * C(S_STAGGER_CUT), 3, false, true });

        v.push_back({ "UTILITY", "MAGNET", b.magnet * P(S_MAGNET), 5, true, true });
        v.push_back({ "UTILITY", "SCRAP GAIN", 100.f * P(S_SCRAP_GAIN), 3, true, true });
        v.push_back({ "UTILITY", "LOAD CAPACITY", b.capacity * P(S_LOAD_CAP), 1, true, true });
        v.push_back({ "UTILITY", "CARGO SLOTS", b.cargo + t[S_CARGO], 0, true, true });
        return v;
    }

} // namespace inv
