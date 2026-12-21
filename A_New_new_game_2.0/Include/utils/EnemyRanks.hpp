/**
 * @file EnemyRanks.hpp
 * @brief Stage 8.0: which rank (Recruit / Soldier / Veteran) a unit spawns at.
 *
 * Every Rakshari unit exists three times in the registry (RAIDER,
 * RAIDER_SOLDIER, RAIDER_VETERAN; built in enemy.lua). Whoever spawns a unit
 * asks for the BASE key; this picks the rank.
 *
 * THE ROLL. A score is summed and `enemy_ranks.spawn.mix` turns it into
 * Recruit / Soldier / Veteran weights (linear between rows):
 *   - depth        levels cleared x per_level
 *   - the ground   the sub-zone's `rank_bonus` (zones.lua). Only Rakshari
 *                  ground has one: open space and neutral ground add nothing.
 *   - bounty rank  the bounty's own record x per_bounty_rank
 *   - gear power   the fitted kit's average rarity (Grey 0 .. Purple 4, an
 *                  empty slot counts as Grey) above what this depth expects,
 *                  x power_weight. A lucky start meets harder enemies sooner.
 *
 * PACKS (Oleg, 15 Dec):
 *   - A pack with a natural leader (a Barge and its Wardogs, a Bloodseeker
 *     and his escort, a POI's `lead`): the leader rolls, the pack matches.
 *   - A mixed squad with no leader (Raiders + Berserkers, a bounty party):
 *     the group rolls once; its most powerful unit (highest threat) is the
 *     leader and takes that rank; the others roll on their own, never above
 *     the leader. So the strongest-looking ship is always the one in charge.
 *
 * DEV: DevState::spawnRank forces a rank (0 = the roll).
 *
 * @version 8.0
 */
#pragma once

#include "core/EntityManager.hpp"
#include "core/EnemyArchetypes.hpp"
#include "utils/LevelGen.hpp"
#include "utils/ZoneArchetypes.hpp"
#include "utils/Inventory.hpp"
#include <sol/sol.hpp>
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <string>
#include <vector>

namespace enemyrank {

    struct Director {
        EntityManager* em = nullptr;
        sol::state* lua = nullptr;
        const enemyarch::EnemyRegistry* reg = nullptr;
        levelgen::LevelState* level = nullptr;
        zonearch::ZoneState* zone = nullptr;
        int forced = 0;              ///< dev: 1..3 forces a rank, 0 = roll

        sol::optional<sol::table> cfg() const {
            if (!lua) return sol::nullopt;
            sol::optional<sol::table> r = (*lua)["enemy_ranks"];
            if (!r) return sol::nullopt;
            return (*r)["spawn"].get<sol::optional<sol::table>>();
        }

        /// Levels cleared before this one.
        int depth() const { return (level && level->active) ? level->level.index : 0; }

        /// The sub-zone under `pos` (its `rank_bonus`), else the current zone.
        float groundBonus(sf::Vector2f pos) const {
            if (!zone || !zone->registry) return 0.f;
            const zonearch::ZoneDef* z = nullptr;
            if (level && level->active) {
                const int c = level->cellOf(pos);
                if (c >= 0 && static_cast<size_t>(c) < level->level.cellZone.size())
                    z = zone->registry->byId(zone->registry->idOf(level->level.cellZone[static_cast<size_t>(c)]));
            }
            if (!z) z = zone->def();
            return (z && z->config.valid()) ? z->config["rank_bonus"].get_or(0.f) : 0.f;
        }

        /// The bounty's record (BountySystem::rank(), same formula and keys).
        float bountyRank() const {
            if (!lua || !em) return 0.f;
            sol::optional<sol::table> r = (*lua)["bounty"]["rank"].get<sol::optional<sol::table>>();
            const float perLevel = r ? (*r)["per_sector"].get_or(2.f) : 2.f;
            const float perScrap = r ? (*r)["per_scrap"].get_or(1.f / 500.f) : 1.f / 500.f;
            const float perKill = r ? (*r)["per_kill"].get_or(1.f / 40.f) : 1.f / 40.f;
            return depth() * perLevel + em->runScrap * perScrap + em->runKills * perKill;
        }

        /// The fitted kit's average rarity, Grey 0 .. Purple 4 (empty = Grey).
        float gearPower() const {
            if (!em || !em->inv) return 0.f;
            float sum = 0.f;
            for (const auto& it : em->inv->fit) if (!it.empty()) sum += static_cast<float>(it.tier);
            return sum / static_cast<float>(inv::FIT_COUNT);
        }

        float score(sf::Vector2f pos) const {
            sol::optional<sol::table> c = cfg();
            const auto k = [&](const char* n, float d) { return c ? (*c)[n].get_or(d) : d; };
            const int lv = depth();
            float s = lv * k("per_level", 1.f);
            s += groundBonus(pos);
            s += bountyRank() * k("per_bounty_rank", 0.08f);
            s += std::max(0.f, gearPower() - lv * k("power_expected", 0.8f)) * k("power_weight", 0.35f);
            return std::clamp(s, 0.f, k("max_score", 4.f));
        }

        /// Recruit / Soldier / Veteran weights for a score.
        void mixFor(float s, float w[3]) const {
            static const float def[5][3] = { { 85, 15, 0 }, { 45, 45, 10 }, { 15, 50, 35 }, { 0, 50, 50 }, { 0, 30, 70 } };
            std::vector<std::array<float, 3>> rows;
            if (sol::optional<sol::table> c = cfg())
                if (sol::optional<sol::table> m = (*c)["mix"])
                    for (size_t i = 1; i <= m->size(); ++i) {
                        sol::optional<sol::table> r = (*m)[i];
                        if (r) rows.push_back({ (*r)[1].get_or(0.f), (*r)[2].get_or(0.f), (*r)[3].get_or(0.f) });
                    }
            if (rows.empty()) for (const auto& r : def) rows.push_back({ r[0], r[1], r[2] });
            const float f = std::clamp(s, 0.f, static_cast<float>(rows.size() - 1));
            const size_t a = static_cast<size_t>(std::floor(f));
            const size_t b = std::min(a + 1, rows.size() - 1);
            const float t = f - static_cast<float>(a);
            for (int i = 0; i < 3; ++i) w[i] = std::max(0.f, rows[a][i] + (rows[b][i] - rows[a][i]) * t);
        }

        /// One rank for a unit spawning at `pos`, at most `cap`.
        int roll(sf::Vector2f pos, int cap = 3) const {
            if (forced >= 1 && forced <= 3) return std::min(forced, cap);
            float w[3];
            mixFor(score(pos), w);
            for (int i = cap; i < 3; ++i) w[i] = 0.f;
            const float tot = w[0] + w[1] + w[2];
            if (tot <= 0.f) return 1;
            float r = (static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX)) * tot;
            for (int i = 0; i < 3; ++i) { r -= w[i]; if (r <= 0.f) return i + 1; }
            return 1;
        }

        /// The archetype id to spawn: `key` (any rank's key) at `rank`.
        uint8_t idFor(const std::string& key, int rank) const {
            if (!reg) return enemyarch::INVALID_ARCHETYPE;
            const uint8_t id = reg->idOf(key);
            if (id == enemyarch::INVALID_ARCHETYPE) return id;
            return reg->ranked(id, rank);
        }

        /// Ranks for a group of base keys (a squad, a party, a POI's guards).
        /// `leadIdx` >= 0: that unit leads and everyone matches it. Otherwise
        /// the most powerful unit (highest threat) leads at the group's roll
        /// and the rest roll on their own, never above it.
        std::vector<int> groupRanks(const std::vector<std::string>& keys, sf::Vector2f pos, int leadIdx = -1) const {
            std::vector<int> out(keys.size(), 1);
            if (keys.empty()) return out;
            const int R = roll(pos);
            if (leadIdx >= 0 && static_cast<size_t>(leadIdx) < keys.size()) {
                std::fill(out.begin(), out.end(), R);
                return out;
            }
            size_t lead = 0; int best = -1;
            for (size_t i = 0; i < keys.size(); ++i) {
                const enemyarch::ArchetypeDef* d = reg ? reg->byKey(keys[i]) : nullptr;
                const int t = d ? d->threatCost : 0;
                if (t > best) { best = t; lead = i; }
            }
            for (size_t i = 0; i < keys.size(); ++i) out[i] = (i == lead) ? R : roll(pos, R);
            return out;
        }
    };

} // namespace enemyrank
