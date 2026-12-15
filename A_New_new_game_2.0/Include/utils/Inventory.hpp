/**
 * @file Inventory.hpp
 * @brief Items, the cargo hold, the fitted kit, the belt and the run log.
 *
 * ============================================================================
 * WHAT LIVES HERE
 * ============================================================================
 *   Catalogue  scripts/items.lua read into C++ once per load: every item's
 *              name, slot, origin, load and icon. Rarity names and colours.
 *   Inventory  The run's gear: the cargo hold, the fitted slots (Plating,
 *              Deflector, Core, Primary A and B, Heavy, 4 Rigs), the belt.
 *              Pure data + the moves the screen can make. No drawing.
 *   RunLog     What the RUN RECORD panel shows: kills by type, objects,
 *              elites, mini-bosses, bosses, the strongest kill.
 *   Icons      assets/ui/items.png, one 128 px cell per icon, plus the two
 *              Rakshari saw frames.
 *
 * ============================================================================
 * RULES THE DATA ENFORCES (Equipment doc B.3, B.4)
 * ============================================================================
 *   - An empty Primary is the Plasma Repeater, an empty Heavy the Rift Bolt,
 *     an empty Core the Stock Drive Core: the STOCK default. A Plasma
 *     Repeater found as loot is a real item with a rarity and sits in the
 *     hold like any other (a purple one is an endgame pick).
 *   - Load is flat per item, never scaled by rarity. Both Primary loadouts
 *     count: the ship carries both guns.
 *   - The hold doesn't count toward load.
 *   - Each gun mount stores its own weapon (barrel[]). Today every barrel of
 *     a loadout holds the same gun; mixed barrels can come later without a
 *     data change.
 *
 * Fitting changes are refused in combat by the SCREEN, not here: the data
 * layer doesn't know about combat.
 *
 * @author Oleg Ivakhiv
 * @version 1.0 (Stage 6.0)
 */

#pragma once

#include <SFML/Graphics.hpp>
#include <sol/sol.hpp>
#include <array>
#include <vector>
#include <string>
#include <unordered_map>
#include <map>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <iostream>
#include "utils/ShipDesign.hpp"
#include "utils/ItemStats.hpp"

namespace inv {

    // ========================================================================
    // ITEM DEFINITIONS
    // ========================================================================

    enum class Slot : std::uint8_t { Plating, Deflector, Core, Primary, Heavy, Rig, Consumable, Material, None };

    inline const char* slotName(Slot s) {
        switch (s) {
        case Slot::Plating:    return "PLATING";
        case Slot::Deflector:  return "DEFLECTOR";
        case Slot::Core:       return "CORE";
        case Slot::Primary:    return "PRIMARY";
        case Slot::Heavy:      return "HEAVY";
        case Slot::Rig:        return "RIG";
        case Slot::Consumable: return "BELT";
        case Slot::Material:   return "MATERIAL";
        default:               return "-";
        }
    }

    inline Slot slotFromString(const std::string& s) {
        if (s == "plating") return Slot::Plating;
        if (s == "deflector") return Slot::Deflector;
        if (s == "core") return Slot::Core;
        if (s == "primary") return Slot::Primary;
        if (s == "heavy") return Slot::Heavy;
        if (s == "rig") return Slot::Rig;
        if (s == "consumable") return Slot::Consumable;
        if (s == "material") return Slot::Material;   // 7.0: what scrapping gives
        return Slot::None;
    }

    struct Item;

    struct ItemDef {
        std::string key;        ///< "spiked_ram_plating"
        std::string name;       ///< "SPIKED RAM PLATING"
        std::string line;       ///< one-line character, for the card
        std::string origin;     ///< "NEUTRAL", "RAKSHARI", "STOCK"...
        Slot  slot = Slot::None;
        float load = 0.f;
        int   icon = 0;         ///< cell in the atlas
        int   maxStack = 1;
        int   minTier = 0, maxTier = 4;   ///< 0..4 = grey..purple
        bool  stock = false;    ///< the default an empty slot falls back to (loot copies are real items)
        bool  rakshari() const { return origin == "RAKSHARI"; }
        // Consumable tuning (placeholders until the sheet sets them)
        float restore = 0.5f, regenBoost = 1.6f, boostTime = 8.f;
        float heal = 0.35f, healTime = 6.f;
        // Stats (ItemStats.hpp)
        std::vector<StatSpec> stats;   ///< the item's own, at tier `statsAt`
        int statsAt = 0;               ///< the tier the numbers are written at (Grey since 6.8)
        std::string family;            ///< rig family: rolls from rig_stats
        std::string bonusFamily;       ///< a Named Rig's bonus pool (its sheet family, 6.8)
        std::string desc;              ///< the long text for the Info window
        std::vector<std::pair<std::string, std::string>> specs;   ///< display-only (weapons)
        int craftCost = 0;             ///< scrap to craft (consumables); 0 = can't
        int value = 0;                 ///< 7.0: a material's worth in scrap when it's scrapped
        std::string salvage;           ///< 7.0: the material this item scraps into ("" = by slot)
        bool endless = false;          ///< 7.2: a ballistic Primary (bullet / pellets): flies till off screen, never rolls Range
    };

    struct Rarity {
        std::string name, rakshari;
        sf::Color color, text;
        float scale = 1.f;             ///< MAIN stats (damage, HP, capacity)
        float scale2 = 1.f;            ///< SECONDARY stats (rates, speeds, range, timings) (6.8)
        int bonus = 0;                 ///< extra stats an item of this tier rolls
    };

    /// An item's tier factors, relative to the tier its numbers are written at.
    struct TierK { float main = 1.f, sec = 1.f; };

    /// The atlas order: assets/ui/items.png, 11 columns of 128 px cells.
    inline const std::vector<std::string>& atlasNames() {
        static const std::vector<std::string> n = {
            "ablative_plating", "afterburner_core", "afterimage_coil", "arc_caster", "barb_thrower",
            "bastion_ward", "bloodrage_inhibitor", "bloodseeker_gland", "breacher_slug", "chain_coil",
            "combine_black_box", "combine_deflector", "combine_standard_core", "composite_plating",
            "cutter_beam", "drift_gyro", "drone_worker", "echo_cogitator", "ember_thrower", "flak_scatter",
            "flicker_shield", "fusion_cell", "ganked_ram_drive", "grapple_harpoon", "grave_magnet",
            "graviton_manipulator", "grudge_engine", "gutter_flak", "hardened_plating", "hollow_heart",
            "hunters_tally", "interceptor_core", "kennel_rig", "last_breath_relay", "limpet_charge",
            "long_haul_reactor", "phase_drive", "plasma_repeater", "pre_collapse_fusion_core", "rail_lance",
            "repair_kit", "rift_bolt", "rift_siphon", "rig_bulkhead_brace", "rig_capacitor", "rig_cargo_rack",
            "rig_cogitator", "rig_coolant_loop", "rig_gyro", "rig_hunters_charm", "rig_load_frame",
            "rig_magnet_coil", "rig_ram_brace", "rig_reflex_loom", "rig_rift_lens", "rig_ward_tuner",
            "scrap_bulwark", "scrapcannon", "seeker_pod", "spiked_ram_plating", "static_hoard",
            "stock_drive_core", "trophy_rig", "twin_autocannon", "vent_choir", "void_needler", "whisper_lattice",
            "frame_rakshari", "frame_rakshari_void",
            "material_alloy", "material_circuits", "material_void_residue",   // 7.0
            "blood_dive_drive", "coolant_flask", "corruption_disruptor" };    // 7.1: their own icons
        return n;
    }
    inline int atlasIndex(const std::string& name) {
        const auto& n = atlasNames();
        const auto it = std::find(n.begin(), n.end(), name);
        return it == n.end() ? -1 : static_cast<int>(it - n.begin());
    }
    inline constexpr int ATLAS_COLS = 11;
    inline constexpr int ATLAS_CELL = 128;
    inline constexpr int FRAME_RAK = 67, FRAME_RAK_VOID = 68;

    class Catalogue {
    public:
        bool load(sol::state& lua) {
            m_defs.clear();
            m_byKey.clear();
            m_rarity.clear();
            sol::optional<sol::table> items = lua["items"];
            if (!items) { std::cerr << "[Inventory] scripts/items.lua: no `items` table\n"; return false; }

            // Sorted keys: the def index must not depend on Lua's hash order.
            std::vector<std::string> keys;
            for (const auto& kv : *items) if (kv.first.is<std::string>()) keys.push_back(kv.first.as<std::string>());
            std::sort(keys.begin(), keys.end());
            for (const auto& k : keys) {
                sol::table t = (*items)[k];
                ItemDef d;
                d.key = k;
                d.name = t["name"].get_or(k);
                d.line = t["line"].get_or(std::string());
                d.origin = t["origin"].get_or(std::string("NEUTRAL"));
                d.slot = slotFromString(t["slot"].get_or(std::string()));
                d.load = t["load"].get_or(0.f);
                d.maxStack = std::max(1, t["stack"].get_or(1));
                d.stock = t["stock"].get_or(false);
                const std::string icon = t["icon"].get_or(k);
                d.icon = atlasIndex(icon);
                if (d.icon < 0) { std::cerr << "[Inventory] no icon '" << icon << "' for " << k << "\n"; d.icon = atlasIndex("rig_cogitator"); }
                sol::optional<sol::table> tiers = t["tiers"];
                if (tiers) {
                    d.minTier = std::clamp((*tiers)[1].get_or(1) - 1, 0, 4);
                    d.maxTier = std::clamp((*tiers)[2].get_or(5) - 1, d.minTier, 4);
                }
                d.restore = t["restore"].get_or(d.restore);
                d.regenBoost = t["regen_boost"].get_or(d.regenBoost);
                d.boostTime = t["boost_time"].get_or(d.boostTime);
                d.heal = t["heal"].get_or(d.heal);
                d.healTime = t["heal_time"].get_or(d.healTime);
                d.family = t["family"].get_or(std::string());
                d.bonusFamily = t["bonus_family"].get_or(std::string());
                d.desc = t["desc"].get_or(std::string());
                d.statsAt = std::clamp(t["stats_at"].get_or(1) - 1, 0, 4);
                d.craftCost = t["craft"].get_or(0);
                d.value = t["value"].get_or(0);
                d.salvage = t["salvage"].get_or(std::string());
                if (sol::optional<sol::table> w = t["weapon"]) {
                    const std::string k = (*w)["kind"].get_or(std::string());
                    d.endless = d.slot == Slot::Primary && (k == "bullet" || k == "pellets");
                }
                if (sol::optional<sol::table> st = t["stats"]) {
                    for (const auto& kv : *st) {
                        if (!kv.first.is<std::string>()) continue;
                        const int s = statFromKey(kv.first.as<std::string>());
                        if (s < 0) { std::cerr << "[Inventory] " << k << ": unknown stat " << kv.first.as<std::string>() << "\n"; continue; }
                        StatSpec sp; sp.stat = static_cast<std::uint8_t>(s);
                        if (kv.second.is<sol::table>()) { sol::table r = kv.second; sp.lo = r[1].get_or(0.f); sp.hi = r[2].get_or(sp.lo); }
                        else sp.lo = sp.hi = kv.second.as<float>();
                        d.stats.push_back(sp);
                    }
                    std::sort(d.stats.begin(), d.stats.end(), [](const StatSpec& a, const StatSpec& b) { return a.stat < b.stat; });
                }
                if (sol::optional<sol::table> sp = t["specs"]) {
                    for (size_t i = 1; i <= sp->size(); ++i) {
                        sol::table p = (*sp)[i];
                        d.specs.emplace_back(p[1].get_or(std::string()), p[2].get_or(std::string()));
                    }
                }
                if (d.slot == Slot::None) { std::cerr << "[Inventory] " << k << ": unknown slot\n"; continue; }
                m_byKey[k] = static_cast<int>(m_defs.size());
                m_defs.push_back(std::move(d));
            }

            sol::optional<sol::table> rar = lua["rarity"];
            for (int i = 1; i <= 5; ++i) {
                Rarity r;
                static const sf::Color fb[5] = { {138,143,150}, {230,221,200}, {47,91,216}, {179,32,42}, {138,63,209} };
                static const char* nm[5] = { "JUNK-RIGGED", "SALVAGE", "COMBINE ISSUE", "HUNTER-GRADE", "VOID-TOUCHED" };
                r.name = nm[i - 1]; r.color = fb[i - 1]; r.text = fb[i - 1];
                if (rar) {
                    sol::optional<sol::table> t = (*rar)[i];
                    if (t) {
                        r.name = (*t)["name"].get_or(r.name);
                        r.rakshari = (*t)["rakshari"].get_or(std::string());
                        r.scale = (*t)["scale"].get_or(1.f);
                        r.scale2 = (*t)["scale2"].get_or(1.f + (r.scale - 1.f) * 0.5f);
                        r.color = color((*t)["color"], r.color);
                        r.text = color((*t)["text"], r.color);
                        r.bonus = (*t)["bonus"].get_or(i - 2 > 0 ? i - 2 : 0);
                    }
                }
                m_rarity.push_back(r);
            }

            // rig_stats: the families and the bonus-stat pool
            m_rigStats.clear();
            if (sol::optional<sol::table> rs = lua["rig_stats"]) {
                std::vector<std::string> rk;
                for (const auto& kv : *rs) if (kv.first.is<std::string>()) rk.push_back(kv.first.as<std::string>());
                std::sort(rk.begin(), rk.end());
                for (const auto& key : rk) {
                    const int s = statFromKey(key);
                    if (s < 0) { std::cerr << "[Inventory] rig_stats: unknown stat " << key << "\n"; continue; }
                    sol::table e = (*rs)[key];
                    RigStat r; r.stat = static_cast<std::uint8_t>(s);
                    r.family = e["family"].get_or(std::string());
                    sol::optional<sol::table> tiers = e["tiers"];
                    for (int i = 0; i < 5; ++i) {
                        if (!tiers) break;
                        sol::object o = (*tiers)[i + 1];
                        if (o.is<sol::table>()) { sol::table p = o; r.lo[i] = p[1].get_or(0.f); r.hi[i] = p[2].get_or(r.lo[i]); }
                        else if (o.valid()) r.lo[i] = r.hi[i] = o.as<float>();
                    }
                    m_rigStats.push_back(r);
                }
            }

            // bonus_pools (6.8): which stats a Red / Purple / Blue bonus may be,
            // per slot. A rig rolls from its own family (a Named Rig from its
            // bonus_family).
            for (auto& p : m_pools) p.clear();
            if (sol::optional<sol::table> bp = lua["bonus_pools"]) {
                const char* names[5] = { "plating", "deflector", "core", "primary", "heavy" };
                for (int i = 0; i < 5; ++i) {
                    sol::optional<sol::table> l = (*bp)[names[i]];
                    if (!l) continue;
                    for (size_t j = 1; j <= l->size(); ++j) {
                        const int s = statFromKey((*l)[j].get_or(std::string()));
                        if (s >= 0) m_pools[i].push_back(static_cast<std::uint8_t>(s));
                        else std::cerr << "[Inventory] bonus_pools." << names[i] << ": unknown stat\n";
                    }
                }
            }
            m_loaded = true;
            return true;
        }

        const std::vector<RigStat>& rigStats() const { return m_rigStats; }

        /// The tier factors of an item relative to its `statsAt` (6.8). An empty
        /// slot's stock default is Grey: 1, 1.
        TierK tierK(int tier, const ItemDef* d) const {
            if (!d) return {};
            const Rarity& a = rarity(d->statsAt);
            const Rarity& b = rarity(tier);
            return { b.scale / std::max(0.01f, a.scale), b.scale2 / std::max(0.01f, a.scale2) };
        }

        /**
         * @brief A new item of `def` at `tier`, its stats rolled.
         *  - the item's own stats, each in its range, scaled from `statsAt` to `tier`;
         *  - a rig family: 2 stats from that family at the tier's range;
         *  - Blue / Red / Purple: `bonus` extra stats (1 / 2 / 3) from the
         *    item's slot pool (bonus_pools) or a rig's own family, never one it
         *    already has (6.8).
         */
        template <class RNG> Item make(int defId, int tier, RNG& rng, int count = 1) const;

        bool loaded() const { return m_loaded; }
        const ItemDef* get(int id) const { return (id >= 0 && id < static_cast<int>(m_defs.size())) ? &m_defs[id] : nullptr; }
        int idOf(const std::string& key) const { const auto it = m_byKey.find(key); return it == m_byKey.end() ? -1 : it->second; }
        const ItemDef* byKey(const std::string& key) const { return get(idOf(key)); }
        const Rarity& rarity(int tier) const {
            static const Rarity none{ "-", "", sf::Color(60, 66, 76), sf::Color(138, 148, 166), 1.f };
            return (tier >= 0 && tier < static_cast<int>(m_rarity.size())) ? m_rarity[tier] : none;
        }
        /// The stock default for a fit slot type, or -1 (Plating, Deflector, Rig).
        int stockFor(Slot s) const {
            for (size_t i = 0; i < m_defs.size(); ++i) if (m_defs[i].stock && m_defs[i].slot == s) return static_cast<int>(i);
            return -1;
        }

    private:
        static sf::Color color(sol::object o, sf::Color fb) {
            if (!o.valid() || !o.is<sol::table>()) return fb;
            sol::table t = o.as<sol::table>();
            return sf::Color(static_cast<std::uint8_t>(t[1].get_or(int(fb.r))),
                static_cast<std::uint8_t>(t[2].get_or(int(fb.g))), static_cast<std::uint8_t>(t[3].get_or(int(fb.b))));
        }
        std::vector<ItemDef> m_defs;
        std::unordered_map<std::string, int> m_byKey;
        std::vector<Rarity> m_rarity;
        std::vector<RigStat> m_rigStats;
        std::array<std::vector<std::uint8_t>, 5> m_pools;   ///< plating, deflector, core, primary, heavy
        bool m_loaded = false;
    public:
        const std::vector<std::uint8_t>& pool(Slot s) const {
            static const std::vector<std::uint8_t> none;
            const int i = static_cast<int>(s);
            return i >= 0 && i < 5 ? m_pools[i] : none;
        }
    };

    // ========================================================================
    // THE RUN'S GEAR
    // ========================================================================

    struct Item {
        int def = -1;
        std::uint8_t tier = 2;    ///< 0..4 grey..purple
        int count = 0;
        std::uint8_t nRolls = 0;
        std::array<Roll, MAX_ROLLS> rolls{};
        bool empty() const { return def < 0 || count <= 0; }
        static Item none() { return Item{}; }
        void addTo(Totals& t) const { for (int i = 0; i < nRolls; ++i) t[rolls[i].stat] += rolls[i].value; }
    };

    template <class RNG>
    Item Catalogue::make(int defId, int tier, RNG& rng, int count) const {
        Item it;
        const ItemDef* d = get(defId);
        if (!d) return it;
        it.def = defId;
        it.tier = static_cast<std::uint8_t>(std::clamp(tier, d->minTier, d->maxTier));
        it.count = std::max(1, std::min(count, d->maxStack));
        if (d->slot == Slot::Consumable || d->slot == Slot::Material) return it;
        std::uniform_real_distribution<float> U(0.f, 1.f);
        auto push = [&](int stat, float lo, float hi, bool bonus) {
            if (it.nRolls >= MAX_ROLLS) return;
            Roll r; r.stat = static_cast<std::uint8_t>(stat); r.bonus = bonus; r.lo = lo; r.hi = hi;
            float v = lo + (hi - lo) * U(rng);
            if (statInfo(stat).unit == Unit::Flat && (stat == S_CARGO || std::fabs(hi - lo) >= 1.f)) v = std::round(v);
            else v = std::round(v * 10.f) / 10.f;
            r.value = v;
            it.rolls[it.nRolls++] = r;
        };
        // The item's own stats: MAIN stats take the full tier scale, the rest
        // the secondary one; a downside never scales (6.8).
        const TierK tk = tierK(it.tier, d);
        for (const StatSpec& s : d->stats) {
            const bool lb = statInfo(s.stat).lowerBetter;
            const float k = isMainStat(s.stat) ? tk.main : tk.sec;
            float lo = scaleTo(s.lo, 1.f, k, lb), hi = scaleTo(s.hi, 1.f, k, lb);
            if (lo > hi) std::swap(lo, hi);
            push(s.stat, lo, hi, false);
        }
        auto has = [&](int stat) { for (int i = 0; i < it.nRolls; ++i) if (it.rolls[i].stat == stat) return true; return false; };
        if (!d->family.empty()) {
            std::vector<const RigStat*> fam;
            for (const auto& r : m_rigStats) if (r.family == d->family) fam.push_back(&r);
            std::shuffle(fam.begin(), fam.end(), rng);
            for (size_t i = 0; i < fam.size() && i < 2; ++i) push(fam[i]->stat, fam[i]->lo[it.tier], fam[i]->hi[it.tier], false);
        }
        // Bonus stats (6.8): only from the item's own slot pool; a rig from its
        // own family (a Named Rig from its bonus_family). Never one it has.
        const std::string& bfam = !d->family.empty() ? d->family : d->bonusFamily;
        const std::vector<std::uint8_t>& slotPool = pool(d->slot);
        for (int b = 0; b < rarity(it.tier).bonus; ++b) {
            std::vector<const RigStat*> cand;
            for (const auto& r : m_rigStats) {
                if (has(r.stat)) continue;
                if (d->endless && r.stat == S_RANGE) continue;   // 7.2: nothing to stretch
                const bool ok = d->slot == Slot::Rig
                    ? (!bfam.empty() && r.family == bfam)
                    : std::find(slotPool.begin(), slotPool.end(), r.stat) != slotPool.end();
                if (ok) cand.push_back(&r);
            }
            if (cand.empty()) break;
            const RigStat* r = cand[std::min(cand.size() - 1, static_cast<size_t>(U(rng) * cand.size()))];
            push(r->stat, r->lo[it.tier], r->hi[it.tier], true);
        }
        return it;
    }

    enum Fit : int { FIT_PLATING, FIT_DEFLECTOR, FIT_CORE, FIT_PRIMARY_A, FIT_PRIMARY_B, FIT_HEAVY,
                     FIT_RIG0, FIT_RIG1, FIT_RIG2, FIT_RIG3, FIT_COUNT };

    inline Slot fitSlotType(int f) {
        switch (f) {
        case FIT_PLATING: return Slot::Plating;
        case FIT_DEFLECTOR: return Slot::Deflector;
        case FIT_CORE: return Slot::Core;
        case FIT_PRIMARY_A: case FIT_PRIMARY_B: return Slot::Primary;
        case FIT_HEAVY: return Slot::Heavy;
        default: return (f >= FIT_RIG0 && f <= FIT_RIG3) ? Slot::Rig : Slot::None;
        }
    }

    /// Where an item sits, for the screen's pick-and-place.
    struct Loc {
        enum Kind : std::uint8_t { None, Cargo, Belt, Fitted } kind = None;
        int idx = -1;
        bool valid() const { return kind != None && idx >= 0; }
        bool operator==(const Loc& o) const { return kind == o.kind && idx == o.idx; }
        bool operator!=(const Loc& o) const { return !(*this == o); }
    };

    enum class LoadBand : std::uint8_t { Free = 0, Heavy = 1, Overloaded = 2 };

    class Inventory {
    public:
        const Catalogue* cat = nullptr;

        std::vector<Item> cargo;
        int cargoBase = 18;            ///< the hold without Cargo Rack rigs

        /// Cargo Rack rigs (6.7): the hold is base + extra. It grows at once;
        /// it shrinks only as far as its tail is empty (anything in a slot
        /// that is going away first moves into a free ordinary slot).
        void setCargoExtra(int extra) {
            const int want = std::clamp(cargoBase + std::max(0, extra), 1, 40);
            const int have = static_cast<int>(cargo.size());
            if (want == have) return;
            if (want > have) { cargo.resize(want); return; }
            for (int i = have - 1; i >= want; --i) {
                if (cargo[i].empty()) continue;
                for (int k = 0; k < want; ++k)
                    if (cargo[k].empty()) { cargo[k] = cargo[i]; cargo[i] = Item{}; break; }
            }
            int n = have;
            while (n > want && cargo[n - 1].empty()) --n;
            cargo.resize(n);
        }
        std::vector<Item> belt;
        std::array<Item, FIT_COUNT> fit{};
        int activePrimary = 0;   ///< 0 = A, 1 = B

        /// One weapon per gun mount, per loadout (def ids; -1 = the stock gun).
        /// Every barrel of a loadout holds the same gun for now.
        std::array<std::array<int, ship::MAX_GUN_MOUNTS>, 2> barrel{};

        void reset(const Catalogue& c, sol::state& lua) {
            cat = &c;
            sol::optional<sol::table> cfg = lua["inventory"];
            const int nc = cfg ? std::clamp((*cfg)["cargo_slots"].get_or(18), 1, 40) : 18;
            const int nb = cfg ? std::clamp((*cfg)["belt_slots"].get_or(8), 1, 8) : 8;
            cargo.assign(nc, Item{});
            cargoBase = nc;
            belt.assign(nb, Item{});
            fit.fill(Item{});
            activePrimary = 0;
            syncBarrels();
            if (cfg) {
                sol::optional<sol::table> kit = (*cfg)["start_kit"];
                if (kit) for (size_t i = 1; i <= kit->size(); ++i) {
                    sol::table e = (*kit)[i];
                    const int id = c.idOf(e["item"].get_or(std::string()));
                    if (id < 0) continue;
                    Item it{ id, 2, std::max(1, e["count"].get_or(1)) };
                    // 7.2 (testing): fit = true puts it straight into the first free slot of its kind.
                    if (e["fit"].get_or(false)) {
                        const ItemDef* d = c.get(id);
                        int f = 0;
                        while (f < FIT_COUNT && !(d && fitSlotType(f) == d->slot && fit[f].empty())) ++f;
                        if (f < FIT_COUNT) { fit[f] = it; syncBarrels(); continue; }
                    }
                    const int b = e["belt"].get_or(0) - 1;
                    if (b >= 0 && b < nb && belt[b].empty()) belt[b] = it;
                    else add(it);
                }
            }
        }

        /// After an F5 rebuilt the catalogue: def ids are re-found by KEY (an
        /// item added to items.lua shifts every id after it). Items whose key
        /// is gone are dropped.
        void remap(const Catalogue& old) {
            if (!cat) return;
            auto fix = [&](Item& it) {
                if (it.empty()) return;
                const ItemDef* d = old.get(it.def);
                it.def = d ? cat->idOf(d->key) : -1;
                if (it.def < 0) it = Item{};
            };
            for (auto& it : cargo) fix(it);
            for (auto& it : belt) fix(it);
            for (auto& it : fit) fix(it);
            syncBarrels();
        }

        /// Dev: fill the hold from `inventory_test_kit` in items.lua.
        int stockTest(sol::state& lua) {
            if (!cat) return 0;
            sol::optional<sol::table> kit = lua["inventory_test_kit"];
            if (!kit) return 0;
            int n = 0;
            for (size_t i = 1; i <= kit->size(); ++i) {
                sol::table e = (*kit)[i];
                const int id = cat->idOf(e["item"].get_or(std::string()));
                const ItemDef* d = cat->get(id);
                if (!d) continue;
                const int tier = std::clamp(e["tier"].get_or(3) - 1, d->minTier, d->maxTier);
                if (add(cat->make(id, tier, rng, std::max(1, e["count"].get_or(1))))) ++n;
            }
            return n;
        }

        // ---- Access ----
        Item* at(const Loc& l) {
            if (l.kind == Loc::Cargo && l.idx >= 0 && l.idx < static_cast<int>(cargo.size())) return &cargo[l.idx];
            if (l.kind == Loc::Belt && l.idx >= 0 && l.idx < static_cast<int>(belt.size())) return &belt[l.idx];
            if (l.kind == Loc::Fitted && l.idx >= 0 && l.idx < FIT_COUNT) return &fit[l.idx];
            return nullptr;
        }
        const ItemDef* def(const Item& it) const { return (cat && !it.empty()) ? cat->get(it.def) : nullptr; }

        /// What a fit slot is actually flying: the fitted item, or the stock default.
        int effectiveDef(int f) const {
            if (!fit[f].empty()) return fit[f].def;
            return cat ? cat->stockFor(fitSlotType(f)) : -1;
        }
        int primarySlot() const { return activePrimary == 0 ? FIT_PRIMARY_A : FIT_PRIMARY_B; }

        // ---- Load ----
        float load() const {
            float l = 0.f;
            for (int f = 0; f < FIT_COUNT; ++f) if (const ItemDef* d = def(fit[f])) l += d->load;
            return l;
        }
        static float capacityFor(sol::state& lua, ship::HullClass c) {
            sol::optional<sol::table> cap = lua["inventory"]["capacity"];
            const char* k = c == ship::HullClass::Light ? "light" : c == ship::HullClass::Heavy ? "heavy" : "medium";
            const float fb = c == ship::HullClass::Light ? 25.f : c == ship::HullClass::Heavy ? 60.f : 40.f;
            return std::max(1.f, cap ? (*cap)[k].get_or(fb) : fb);
        }
        static LoadBand bandFor(sol::state& lua, float load, float cap) {
            sol::optional<sol::table> cfg = lua["inventory"];
            const float h = cfg ? (*cfg)["heavy_at"].get_or(0.7f) : 0.7f;
            const float o = cfg ? (*cfg)["overload_at"].get_or(1.0f) : 1.0f;
            const float r = load / std::max(1.f, cap);
            return r > o + 1e-4f ? LoadBand::Overloaded : (r >= h - 1e-4f ? LoadBand::Heavy : LoadBand::Free);
        }

        // ---- Adding (loot, kit pickups) ----
        /// Consumables merge into stacks (belt first), then take an empty belt
        /// slot, then the hold. Gear goes to the hold. False = no room.
        bool add(Item it) {
            const ItemDef* d = def(it);
            if (!d) return false;
            if (d->slot == Slot::Consumable) {
                for (auto* list : { &belt, &cargo })
                    for (auto& s : *list) {
                        if (it.count <= 0) return true;
                        if (s.def == it.def && !s.empty() && s.count < d->maxStack) {
                            const int n = std::min(it.count, d->maxStack - s.count);
                            s.count += n; it.count -= n;
                        }
                    }
                while (it.count > 0) {
                    Item* free = firstEmpty(belt);
                    if (!free) free = firstEmpty(cargo);
                    if (!free) return false;
                    const int n = std::min(it.count, d->maxStack);
                    *free = Item{ it.def, it.tier, n };
                    it.count -= n;
                }
                return true;
            }
            if (d->slot == Slot::Material) {            // 7.0: materials stack in the hold
                for (auto& s : cargo) {
                    if (it.count <= 0) return true;
                    if (s.def == it.def && !s.empty() && s.count < d->maxStack) {
                        const int n = std::min(it.count, d->maxStack - s.count);
                        s.count += n; it.count -= n;
                    }
                }
                while (it.count > 0) {
                    Item* free = firstEmpty(cargo);
                    if (!free) return false;
                    const int n = std::min(it.count, d->maxStack);
                    *free = Item{ it.def, it.tier, n };
                    it.count -= n;
                }
                return true;
            }
            Item* free = firstEmpty(cargo);
            if (!free) return false;
            it.count = 1;
            *free = it;
            return true;
        }
        bool hasRoomFor(const Item& it) const {
            const ItemDef* d = def(it);
            if (!d) return false;
            if (d->slot == Slot::Consumable) {
                for (const auto* list : { &belt, &cargo })
                    for (const auto& s : *list) if (s.empty() || (s.def == it.def && s.count < d->maxStack)) return true;
                return false;
            }
            for (const auto& s : cargo) if (s.empty() || (d->slot == Slot::Material && s.def == it.def && s.count < d->maxStack)) return true;
            return false;
        }

        int countOf(int defId) const {
            int n = 0;
            for (const auto* list : { &belt, &cargo }) for (const auto& s : *list) if (!s.empty() && s.def == defId) n += s.count;
            return n;
        }

        // ---- The screen's moves ----
        /// Can `it` go into `to`? (Ignores combat; the screen checks that.)
        bool accepts(const Loc& to, const Item& it) const {
            if (it.empty()) return true;               // moving "nothing" in is a clear
            const ItemDef* d = def(it);
            if (!d) return false;
            if (to.kind == Loc::Cargo) return true;
            if (to.kind == Loc::Belt) return d->slot == Slot::Consumable;
            if (to.kind == Loc::Fitted) return fitSlotType(to.idx) == d->slot;
            return false;
        }

        /// Move what is at `from` to `to`. An occupied target swaps back, if the
        /// source can take it; same-item consumable stacks merge. False = refused.
        bool move(const Loc& from, const Loc& to) {
            Item* a = at(from);
            Item* b = at(to);
            if (!a || !b || from == to || a->empty()) return false;
            if (!accepts(to, *a)) return false;
            // merge stacks
            if (!b->empty() && b->def == a->def) {
                const ItemDef* d = def(*a);
                if (d && d->maxStack > 1) {
                    const int n = std::min(a->count, d->maxStack - b->count);
                    if (n <= 0) return false;
                    b->count += n; a->count -= n;
                    if (a->count <= 0) *a = Item{};
                    syncBarrels();
                    return true;
                }
            }
            if (!accepts(from, *b)) return false;
            std::swap(*a, *b);
            syncBarrels();
            return true;
        }

        /// Fit `from` into the slot it belongs in (the first free Rig, or the
        /// active Primary loadout). Returns the target, or an invalid Loc.
        Loc quickFitTarget(const Loc& from) const {
            const Item* it = const_cast<Inventory*>(this)->at(from);
            const ItemDef* d = it ? def(*it) : nullptr;
            if (!d) return {};
            if (from.kind == Loc::Fitted) {                       // unfit: first empty hold slot
                for (size_t i = 0; i < cargo.size(); ++i) if (cargo[i].empty()) return { Loc::Cargo, static_cast<int>(i) };
                return {};
            }
            if (d->slot == Slot::Consumable) {
                if (from.kind == Loc::Belt) {
                    for (size_t i = 0; i < cargo.size(); ++i) if (cargo[i].empty()) return { Loc::Cargo, static_cast<int>(i) };
                    return {};
                }
                for (size_t i = 0; i < belt.size(); ++i) if (belt[i].empty() || belt[i].def == it->def) return { Loc::Belt, static_cast<int>(i) };
                return {};
            }
            switch (d->slot) {
            case Slot::Plating:   return { Loc::Fitted, FIT_PLATING };
            case Slot::Deflector: return { Loc::Fitted, FIT_DEFLECTOR };
            case Slot::Core:      return { Loc::Fitted, FIT_CORE };
            case Slot::Heavy:     return { Loc::Fitted, FIT_HEAVY };
            case Slot::Primary:   return { Loc::Fitted, primarySlot() };
            case Slot::Rig:
                for (int r = FIT_RIG0; r <= FIT_RIG3; ++r) if (fit[r].empty()) return { Loc::Fitted, r };
                return { Loc::Fitted, FIT_RIG0 };
            default: return {};
            }
        }

        /// Jettison. (The stock default in an empty slot isn't an item: nothing to drop.)
        bool drop(const Loc& l) {
            Item* it = at(l);
            if (!it || it->empty()) return false;
            *it = Item{};
            syncBarrels();
            return true;
        }

        /// Spend one consumable from belt slot b. False = empty.
        bool consumeBelt(int b) {
            if (b < 0 || b >= static_cast<int>(belt.size()) || belt[b].empty()) return false;
            if (--belt[b].count <= 0) belt[b] = Item{};
            return true;
        }

        // ---- Stats ----
        /// Every fitted item's rolls, summed.
        Totals totals() const {
            Totals t{}; t.fill(0.f);
            for (const auto& f : fit) if (!f.empty()) f.addTo(t);
            return t;
        }

        /// Split `n` off the stack at `l` into the first free slot of the same
        /// kind (the belt for a belt stack, else the hold), or the other kind.
        bool split(const Loc& l, int n) {
            Item* s = at(l);
            if (!s || s->empty() || n <= 0 || n >= s->count) return false;
            Item* dst = nullptr;
            if (l.kind == Loc::Belt) { dst = firstEmpty(belt); if (!dst) dst = firstEmpty(cargo); }
            else {
                dst = firstEmpty(cargo);
                const ItemDef* d = def(*s);
                if (!dst && d && d->slot == Slot::Consumable) dst = firstEmpty(belt);   // 7.0: materials never land on the belt
            }
            if (!dst) return false;
            *dst = *s;
            dst->count = n;
            s->count -= n;
            return true;
        }

        std::mt19937 rng{ std::random_device{}() };

        int barrelWeapon(int loadout, int gunSlot) const {
            if (loadout < 0 || loadout > 1 || gunSlot < 0 || gunSlot >= ship::MAX_GUN_MOUNTS) return -1;
            return barrel[loadout][gunSlot];
        }

    private:
        static Item* firstEmpty(std::vector<Item>& v) {
            for (auto& s : v) if (s.empty()) return &s;
            return nullptr;
        }
        void syncBarrels() {
            for (int l = 0; l < 2; ++l) {
                const int d = fit[l == 0 ? FIT_PRIMARY_A : FIT_PRIMARY_B].empty() ? -1 : fit[l == 0 ? FIT_PRIMARY_A : FIT_PRIMARY_B].def;
                barrel[l].fill(d);
            }
        }
    };

    // ========================================================================
    // RUN LOG (the RUN RECORD panel)
    // ========================================================================

    struct RunLog {
        std::map<std::string, int> kills;      ///< archetype display name -> count
        std::map<std::string, sf::Color> killColor;
        int total = 0, objects = 0, elites = 0, miniBosses = 0, bosses = 0;
        std::string strongest;                 ///< display name
        std::string strongestKind;             ///< "MINI-BOSS", "ELITE", ""
        float strongestHp = 0.f;
        int strongestSector = 0;
        float sectorTime = 0.f;

        void reset() { *this = RunLog{}; }
    };

    // ========================================================================
    // ICON ATLAS
    // ========================================================================

    class Icons {
    public:
        static Icons& get() { static Icons s; return s; }

        bool ready() {
            if (!m_tried) {
                m_tried = true;
                m_ok = m_tex.loadFromFile("assets/ui/items.png");
                if (m_ok) { m_tex.setSmooth(true); (void)m_tex.generateMipmap(); }
                else std::cerr << "[Inventory] assets/ui/items.png not found: item icons off\n";
            }
            return m_ok;
        }

        /// Draw icon cell `idx` into the square at (x, y), side `size`.
        void draw(sf::RenderTarget& t, int idx, float x, float y, float size, std::uint8_t alpha = 255) {
            if (idx < 0 || !ready()) return;
            sf::Sprite s(m_tex, sf::IntRect({ (idx % ATLAS_COLS) * ATLAS_CELL, (idx / ATLAS_COLS) * ATLAS_CELL },
                { ATLAS_CELL, ATLAS_CELL }));
            const float k = size / static_cast<float>(ATLAS_CELL);
            s.setScale({ k, k });
            s.setPosition({ x, y });
            s.setColor(sf::Color(255, 255, 255, alpha));
            t.draw(s);
        }

        /// The Rakshari saw frame around a box at (x, y, side). Its band runs
        /// 8..92 of the cell, so it is drawn at side / 0.84 and offset 8 %.
        void frame(sf::RenderTarget& t, bool voidTier, float x, float y, float side) {
            const float S = side / 0.84f;
            draw(t, voidTier ? FRAME_RAK_VOID : FRAME_RAK, x - S * 0.08f, y - S * 0.08f, S);
        }

    private:
        sf::Texture m_tex;
        bool m_tried = false, m_ok = false;
    };

} // namespace inv
