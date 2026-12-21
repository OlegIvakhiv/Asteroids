/**
 * @file LootSystem.hpp
 * @brief Gear in the world: rolling drops, the pickups, the magnet, the loot feed.
 *
 * ============================================================================
 * WHERE LOOT COMES FROM
 * ============================================================================
 * Anything that can drop gear posts a request to EntityManager::lootRequests
 * (plain data: where, how fast, which source). This system drains them once
 * per logic pass and rolls:
 *
 *   enemy kill    source = archetype key (RAIDER, BARGE, DREADNOUGHT...)
 *                 -> items.lua loot.sources[key]: chance, count, min tier
 *                 + a POI loot carrier (Barge with loot) rolls loot.carrier too
 *   object break  the object's own item_chance / item_count / item_min_tier
 *                 (asteroids.lua: caches, the derelict)
 *   DROP          InventoryScreen's DROP puts the exact item back in space
 *
 * A ShadowWorld never runs this system: SystemManager clears the queue there
 * like the sound queue, so the terminal's hidden fights never drop gear.
 *
 * ============================================================================
 * HOW A DROP ROLLS
 * ============================================================================
 *   tier  rarity_weights (sheet: 50/28/14/6/2), floored at the source's
 *         min tier; each sector cleared adds `sector_luck` chance to go up one.
 *   item  every catalogue item whose tier range has that tier, weighted by
 *         its `drop` (default 1). Faction gear (Rakshari...) only from that
 *         faction's sources, at `faction_share` of their Red/Purple rolls.
 *   stats Catalogue::make rolls them.
 *
 * ============================================================================
 * THE PICKUP
 * ============================================================================
 * The item's icon in a tier-coloured diamond, bobbing; Red and Purple stand in
 * a thin light beam you can see from across a fight. Close by, its name shows.
 * Fly over it (or into the magnet) to take it -- unless the hold is full: then
 * it stays put and says HOLD FULL. Items last `lifetime` s, blinking at the end.
 *
 * @author Oleg Ivakhiv
 * @version 1.0 (Stage 6.2)
 */

#pragma once

#include "ISystem.hpp"
#include "core/EntityManager.hpp"
#include "utils/Inventory.hpp"
#include "utils/UiPalette.hpp"
#include "utils/LuaConfig.hpp"
#include <SFML/Graphics.hpp>
#include <sol/sol.hpp>
#include <cmath>
#include <deque>
#include <random>
#include <string>
#include <vector>

class LootSystem : public ISystem {
public:
    void init(const SystemContext& ctx) override {
        m_em = ctx.em;
        m_lua = ctx.lua;
        m_window = ctx.window;
        m_playerEntityId = ctx.playerEntityId;
        m_level = ctx.level;
    }
    void setRefs(inv::Inventory* inv) { m_inv = inv; }
    void setFont(const sf::Font* f) { m_font = f; }
    void setSector(int s) { m_sector = s; }

    /// Everything on the ground goes (restart, rift jump).
    void clear() { m_drops.clear(); }

    /// Put an exact item into space (DROP from the inventory screen).
    void spawn(const inv::Item& it, sf::Vector2f pos, sf::Vector2f vel, float delay = 0.6f) {
        Drop d;
        d.item = it;
        d.pos = pos;
        d.vel = vel;
        d.delay = delay;
        d.spin = std::uniform_real_distribution<float>(0.f, 6.28f)(m_rng);
        m_drops.push_back(d);
    }

    /// DROP: just behind the ship, drifting off, and not taken back at once.
    void spawnFromShip(const inv::Item& it) {
        if (!m_em) return;
        const size_t p = m_em->getEntityIndex(m_playerEntityId);
        if (p == (size_t)-1) return;
        const float a = std::uniform_real_distribution<float>(0.f, 6.2831f)(m_rng);
        spawn(it, m_em->transforms[p].position, sf::Vector2f(std::cos(a), std::sin(a)) * 90.f, 1.0f);
        m_drops.back().dropped = true;   // no magnet; taken back only by flying over it after leaving it
    }

    // ========================================================================
    // LOGIC
    // ========================================================================

    void update(float dt) override {
        if (!m_em || !m_lua || !m_inv || !m_inv->cat) { if (m_em) m_em->lootRequests.clear(); return; }
        for (const auto& r : m_em->lootRequests) roll(r);
        m_em->lootRequests.clear();
        if (dt <= 0.f) return;

        sol::optional<sol::table> L = (*m_lua)["loot"];
        const float life = L ? (*L)["lifetime"].get_or(180.f) : 180.f;
        const float collectR = L ? (*L)["collect_radius"].get_or(40.f) : 40.f;
        const size_t p = m_em->getEntityIndex(m_playerEntityId);
        const bool alive = p != (size_t)-1 && b2Body_IsValid(m_em->physics[p].bodyId);
        const float magnetR = (L ? (*L)["magnet_radius"].get_or(120.f) : 120.f)
            * (alive ? m_em->players[p].gear.magnetMul : 1.f);   // Magnet Coil rigs pull gear too
        sf::Vector2f pp, pv;
        if (alive) {
            pp = m_em->transforms[p].position;
            const b2Vec2 v = b2Body_GetLinearVelocity(m_em->physics[p].bodyId);
            pv = { v.x * SCALE, v.y * SCALE };
        }
        const float decay = std::exp(-1.8f * dt);
        for (size_t i = m_drops.size(); i-- > 0;) {
            Drop& d = m_drops[i];
            d.age += dt;
            d.full = false;
            if (d.age > life) { m_drops[i] = m_drops.back(); m_drops.pop_back(); continue; }
            d.pulled = false;
            if (alive && d.age > d.delay) {
                sf::Vector2f to = pp - d.pos;
                const float dist = std::sqrt(to.x * to.x + to.y * to.y);
                const bool room = m_inv->hasRoomFor(d.item);
                if (d.dropped && !d.armed) {          // you threw it away: leave it be until you've left it
                    if (dist > magnetR * 2.f) d.armed = true;
                    if (!d.pulled) d.vel *= decay;
                    d.pos += d.vel * dt;
                    continue;
                }
                if (!room && dist < magnetR * 1.6f) d.full = true;
                if (room && dist < collectR) {
                    take(d);
                    m_drops[i] = m_drops.back(); m_drops.pop_back();
                    continue;
                }
                if (room && dist < magnetR && !d.dropped) {
                    to /= std::max(1.f, dist);
                    const sf::Vector2f target = pv + to * (260.f + 360.f * (1.f - dist / magnetR));
                    d.vel += (target - d.vel) * (1.f - std::exp(-10.f * dt));
                    d.pulled = true;
                }
            }
            if (!d.pulled) d.vel *= decay;
            d.pos += d.vel * dt;
        }
        for (auto& f : m_feed) f.t -= dt;
        while (!m_feed.empty() && m_feed.front().t <= 0.f) m_feed.pop_front();
    }

    // ========================================================================
    // DRAWING
    // ========================================================================

    /// World view, after the scrap.
    void draw() {
        if (!m_window || !m_inv || !m_inv->cat || m_drops.empty()) return;
        sol::optional<sol::table> L = (*m_lua)["loot"];
        const float life = L ? (*L)["lifetime"].get_or(180.f) : 180.f;
        const size_t p = m_em->getEntityIndex(m_playerEntityId);
        const sf::Vector2f pp = (p != (size_t)-1) ? m_em->transforms[p].position : sf::Vector2f{ 1e9f, 1e9f };
        inv::Icons& icons = inv::Icons::get();
        sf::RenderTarget& t = *m_window;
        // Only the nearest drop shows its name: a pile would be a word salad.
        const Drop* nearest = nullptr;
        float best = 300.f * 300.f;
        for (const Drop& d : m_drops) {
            const sf::Vector2f dd = pp - d.pos;
            const float q = dd.x * dd.x + dd.y * dd.y;
            if (q < best) { best = q; nearest = &d; }
        }
        for (const Drop& d : m_drops) {
            const inv::ItemDef* def = m_inv->cat->get(d.item.def);
            if (!def) continue;
            const float left = life - d.age;
            if (left < 15.f && std::fmod(d.age * (2.f + 6.f * (1.f - left / 15.f)), 1.f) > 0.6f) continue;
            const bool cons = def->slot == inv::Slot::Consumable || def->slot == inv::Slot::Material;
            const inv::Rarity& r = m_inv->cat->rarity(d.item.tier);
            const sf::Color c = cons ? sf::Color(20, 150, 159) : (def->rakshari() ? sf::Color(210, 86, 43) : r.color);
            const sf::Vector2f at = d.pos + sf::Vector2f(0.f, std::sin(d.age * 2.4f) * 2.5f);

            // the light beam: Red and Purple (and faction gear) only
            if (!cons && d.item.tier >= 3) {
                const float h = 150.f;
                for (int k = 0; k < 3; ++k) {
                    sf::RectangleShape b({ 3.f - k, h * (1.f - k * 0.3f) });
                    b.setOrigin({ (3.f - k) * 0.5f, h * (1.f - k * 0.3f) });
                    b.setPosition(at);
                    b.setFillColor(sf::Color(c.r, c.g, c.b, static_cast<std::uint8_t>(70 + 40 * k)));
                    t.draw(b);
                }
            }
            // the diamond, turning slowly, and a pulse ring when it's new
            sf::RectangleShape dm({ 30.f, 30.f });
            dm.setOrigin({ 15.f, 15.f });
            dm.setPosition(at);
            dm.setRotation(sf::degrees(45.f + std::sin(d.age * 0.8f + d.spin) * 10.f));
            dm.setFillColor(sf::Color(6, 9, 14, 230));
            dm.setOutlineThickness(2.f);
            dm.setOutlineColor(d.pulled ? sf::Color(255, 255, 255) : c);
            t.draw(dm);
            if (d.age < 1.2f) {
                const float k = d.age / 1.2f;
                sf::CircleShape ring(14.f + 40.f * k, 24);
                ring.setOrigin({ ring.getRadius(), ring.getRadius() });
                ring.setPosition(at);
                ring.setFillColor(sf::Color::Transparent);
                ring.setOutlineThickness(2.f);
                ring.setOutlineColor(sf::Color(c.r, c.g, c.b, static_cast<std::uint8_t>(200 * (1.f - k))));
                t.draw(ring);
            }
            icons.draw(t, def->icon, at.x - 15.f, at.y - 15.f, 30.f);

            // close by: the name (and HOLD FULL)
            if (m_font && &d == nearest) {
                std::string name = def->name;
                if (cons && d.item.count > 1) name += " x" + std::to_string(d.item.count);
                const sf::Color tc = cons ? sf::Color(95, 214, 224) : (def->rakshari() ? sf::Color(236, 120, 80) : r.text);
                const float w = ui::labelWidth(m_font, name, 12, 1.4f);
                ui::label(t, m_font, at.x - w * 0.5f, at.y + 22.f, name, 12, tc, 1.4f);
                if (d.full) {
                    const float w2 = ui::labelWidth(m_font, "HOLD FULL", 10, 1.4f);
                    ui::label(t, m_font, at.x - w2 * 0.5f, at.y + 38.f, "HOLD FULL", 10, sf::Color(255, 120, 90), 1.4f);
                }
            }
        }
    }

    /// The loot feed, bottom-left of the HUD (window pixels).
    void drawHud() {
        if (!m_window || !m_font || m_feed.empty()) return;
        const float H = static_cast<float>(m_window->getSize().y);
        float y = H - 64.f;
        for (auto it = m_feed.rbegin(); it != m_feed.rend(); ++it) {
            const float a = std::clamp(it->t / 0.6f, 0.f, 1.f);
            inv::Icons::get().draw(*m_window, it->icon, 26.f, y - 4.f, 24.f, static_cast<std::uint8_t>(255 * a));
            ui::label(*m_window, m_font, 58.f, y, it->text, 13, ui::alpha(it->color, a), 1.5f);
            y -= 30.f;
        }
    }

    size_t count() const { return m_drops.size(); }

private:
    struct Drop {
        inv::Item item;
        sf::Vector2f pos{}, vel{};
        float age = 0.f, delay = 0.6f, spin = 0.f;
        bool pulled = false, full = false;
        bool dropped = false, armed = false;   ///< thrown out of the hold by the player
    };
    struct Feed { std::string text; sf::Color color; int icon = 0; float t = 4.f; };

    void take(const Drop& d) {
        const inv::ItemDef* def = m_inv->cat->get(d.item.def);
        if (!def || !m_inv->add(d.item)) return;
        const bool cons = def->slot == inv::Slot::Consumable || def->slot == inv::Slot::Material;
        const inv::Rarity& r = m_inv->cat->rarity(d.item.tier);
        Feed f;
        f.icon = def->icon;
        f.text = "+ " + def->name;
        if (cons && d.item.count > 1) f.text += " x" + std::to_string(d.item.count);
        if (!cons) f.text += "  " + ((def->rakshari() && !r.rakshari.empty()) ? r.rakshari : r.name);
        f.color = cons ? sf::Color(95, 214, 224) : (def->rakshari() ? sf::Color(236, 120, 80) : r.text);
        m_feed.push_back(f);
        while (m_feed.size() > 5) m_feed.pop_front();
        m_em->sfxUi("hud.beacon.pickup", 0.9f, d.item.tier >= 3 && !cons ? 0.8f : 1.1f);
    }

    /// One request -> zero or more drops.
    void roll(const EntityManager::LootRequest& rq) {
        sol::optional<sol::table> L = (*m_lua)["loot"];
        if (!L) return;
        float chance = rq.chance;
        int count = rq.count, minTier = rq.minTier;
        std::string faction = rq.faction;
        if (!rq.source.empty()) {
            sol::optional<sol::table> s = (*L)["sources"][rq.source];
            if (s) {
                chance = (*s)["chance"].get_or(0.f);
                count = (*s)["count"].get_or(1);
                minTier = (*s)["min_tier"].get_or(1) - 1;
                faction = (*s)["faction"].get_or(faction);
            }
            // 8.0: a Soldier or Veteran drops more, and better
            if (sol::optional<sol::table> rk = (*L)["rank"]) {
                const int r = std::clamp(rq.rank, 1, 3);
                chance = std::min(1.f, chance * (*rk)["chance"][r].get_or(1.f));
                minTier = std::min(4, minTier + (*rk)["floor"][r].get_or(0));
            }
        }
        std::uniform_real_distribution<float> U(0.f, 1.f);
        auto once = [&](float ch, int n, int mt) {
            if (ch <= 0.f) return;
            for (int k = 0; k < std::max(1, n); ++k) {
                if (U(m_rng) > ch) continue;
                const inv::Item it = rollItem(std::max(0, mt), faction);
                if (it.empty()) continue;
                const float a = U(m_rng) * 6.2831f;
                spawn(it, rq.pos, sf::Vector2f(std::cos(a), std::sin(a)) * (70.f + 90.f * U(m_rng)) + rq.vel * 0.3f, 0.8f);
            }
        };
        once(chance, count, minTier);
        if (rq.carrier) {
            sol::optional<sol::table> c = (*L)["carrier"];
            if (c) once((*c)["chance"].get_or(0.5f), (*c)["count"].get_or(1), (*c)["min_tier"].get_or(2) - 1);
        }
    }

    inv::Item rollItem(int minTier, const std::string& faction) {
        sol::table L = (*m_lua)["loot"];
        std::uniform_real_distribution<float> U(0.f, 1.f);
        // tier
        float w[5] = { 50, 28, 14, 6, 2 };
        if (sol::optional<sol::table> rw = L["rarity_weights"]) for (int i = 0; i < 5; ++i) w[i] = (*rw)[i + 1].get_or(w[i]);
        float sum = 0.f;
        for (int i = minTier; i < 5; ++i) sum += w[i];
        float x = U(m_rng) * std::max(0.001f, sum);
        int tier = 4;
        for (int i = minTier; i < 5; ++i) { if (x < w[i]) { tier = i; break; } x -= w[i]; }
        const float luck = L["sector_luck"].get_or(0.08f) * static_cast<float>(m_sector);
        if (tier < 4 && U(m_rng) < luck) ++tier;

        // pool
        const bool factionPick = !faction.empty() && tier >= 3 && U(m_rng) < L["faction_share"].get_or(0.45f);
        std::vector<std::pair<int, float>> pool;
        float total = 0.f;
        sol::optional<sol::table> items = (*m_lua)["items"];
        for (int id = 0;; ++id) {
            const inv::ItemDef* d = m_inv->cat->get(id);
            if (!d) break;
            if (d->slot == inv::Slot::Consumable || d->slot == inv::Slot::Material) continue;
            if (tier < d->minTier || tier > d->maxTier) continue;
            const bool neutral = d->origin == "NEUTRAL" || d->origin == "STOCK";
            if (factionPick ? (d->origin != faction) : !neutral) continue;
            float dw = 1.f;
            if (items) dw = (*items)[d->key]["drop"].get_or(d->origin == "STOCK" ? 0.35f : 1.f);
            if (dw <= 0.f) continue;
            pool.emplace_back(id, dw);
            total += dw;
        }
        if (pool.empty()) return {};
        float y = U(m_rng) * total;
        int pick = pool.back().first;
        for (const auto& e : pool) { if (y < e.second) { pick = e.first; break; } y -= e.second; }
        return m_inv->cat->make(pick, tier, m_rng);
    }

    EntityManager* m_em = nullptr;
    sol::state* m_lua = nullptr;
    sf::RenderWindow* m_window = nullptr;
    const sf::Font* m_font = nullptr;
    uint32_t m_playerEntityId = 0;
    levelgen::LevelState* m_level = nullptr;
    inv::Inventory* m_inv = nullptr;
    int m_sector = 0;
    std::vector<Drop> m_drops;
    std::deque<Feed> m_feed;
    std::mt19937 m_rng{ std::random_device{}() };
};
