/**
 * @file TargetDummies.hpp
 * @brief Dev target dummies (stage 6.8b; replaced 6.8a's firing range).
 *
 * ARMORY tab -> TARGET DUMMIES. Three dummy hulls appear just ahead of the
 * ship, inside what the screen shows: a small one (Wardog), a medium one
 * (Raider) and a large one (Barge), side by side about 260 px out.
 *
 *  - They never act (held in a stun, out of COMBAT), never move, never die:
 *    every frame the damage they took is booked and their hull is put back.
 *  - They never set HUNT mode, never alert anyone (EnemyComponent::dummy:
 *    provoke() and the Cruise check skip them), pay no scrap, loot or heat.
 *  - Under each: DPS over the last second, the best second, and the total.
 *
 * Press the button again to clear them. Removed at the end of the frame
 * (SystemManager calls update() there), never mid-iteration.
 *
 * @author Oleg Ivakhiv
 * @version 1.1 (stage 6.8b)
 */

#pragma once

#include "core/EntityManager.hpp"
#include "utils/TerminalUI.hpp"
#include "utils/UiPalette.hpp"
#include <SFML/Graphics.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <string>
#include <vector>

class TargetDummies {
public:
    using SpawnFn = std::function<uint32_t(const std::string&, sf::Vector2f)>;

    void init(EntityManager* em, sf::RenderWindow* win, uint32_t playerId, SpawnFn spawn) {
        m_dummies.clear();   // a new run: the old ones went with the old world (ids restart)
        m_em = em;
        m_window = win;
        m_playerId = playerId;
        m_spawn = std::move(spawn);
        m_toggle = false;
    }
    void setFont(const sf::Font* f) { m_font = f; }

    void requestToggle() { m_toggle = true; }
    bool active() const { return !m_dummies.empty(); }

    /// End of frame: spawn / clear, book damage, hold them still.
    void update(float dt) {
        if (!m_em) return;
        const size_t pi = m_em->getEntityIndex(m_playerId);
        if (m_toggle) {
            m_toggle = false;
            if (active()) clear();
            else if (pi != (size_t)-1) start(pi);
        }
        if (!active()) return;
        m_t += dt;
        for (Dummy& d : m_dummies) {
            const size_t j = d.id ? m_em->getEntityIndex(d.id) : (size_t)-1;
            if (j == (size_t)-1 || j >= m_em->healths.size()) { d.id = 0; continue; }
            auto& hp = m_em->healths[j];
            const float took = std::max(0.f, kHp - hp.currentHp);
            if (took > 0.f) { d.hits.push_back({ m_t, took }); d.total += took; }
            hp.maxHp = kHp;
            hp.currentHp = kHp;
            hp.stunTimer = 1000.f;      // never acts (burns still tick and count)
            auto& ec = m_em->enemies[j];
            ec.dummy = true;
            ec.playerHitTimer = 0.f;
            ec.attackedByPlayer = false;
            ec.visualState = EnemyState::PATROL;
            while (!d.hits.empty() && d.hits.front().t < m_t - 1.f) d.hits.pop_front();
            float s = 0.f;
            for (const auto& h : d.hits) s += h.dmg;
            d.dps = s;
            d.peak = std::max(d.peak, s);
            if (b2Body_IsValid(m_em->physics[j].bodyId)) {
                b2Body_SetTransform(m_em->physics[j].bodyId, { d.home.x / SCALE, d.home.y / SCALE }, b2Body_GetRotation(m_em->physics[j].bodyId));
                b2Body_SetLinearVelocity(m_em->physics[j].bodyId, { 0.f, 0.f });
                b2Body_SetAngularVelocity(m_em->physics[j].bodyId, 0.f);
            }
            m_em->transforms[j].position = d.home;
        }
    }

    /// Readouts under the dummies (world view).
    void drawWorld() {
        if (!active() || !m_window || !m_font) return;
        char b[64];
        for (const Dummy& d : m_dummies) {
            const size_t j = d.id ? m_em->getEntityIndex(d.id) : (size_t)-1;
            if (j == (size_t)-1) continue;
            const sf::Vector2f p = m_em->transforms[j].position;
            const float y = p.y + d.radius + 14.f;
            ui::label(*m_window, m_font, p.x - 64.f, y, d.label, 13, sf::Color(255, 120, 90), 1.5f);
            std::snprintf(b, sizeof b, "%.0f DPS  BEST %.0f", d.dps, d.peak);
            ui::label(*m_window, m_font, p.x - 64.f, y + 18.f, b, 13, d.dps > 0.f ? ui::TEXT : sf::Color(130, 138, 150), 1.5f);
            std::snprintf(b, sizeof b, "TOTAL %.0f", d.total);
            ui::label(*m_window, m_font, p.x - 64.f, y + 36.f, b, 13, sf::Color(130, 138, 150), 1.5f);
        }
    }

    /// One line per dummy, for the test harness.
    std::string dump() const {
        std::string s;
        char b[128];
        for (const Dummy& d : m_dummies) {
            std::snprintf(b, sizeof b, "%s dps %.0f best %.0f total %.0f | ", d.label.c_str(), d.dps, d.peak, d.total);
            s += b;
        }
        return s;
    }
    bool dummyPos(int i, sf::Vector2f& out) const {
        if (i < 0 || i >= static_cast<int>(m_dummies.size())) return false;
        out = m_dummies[i].home;
        return true;
    }

    /// Remove them (they don't die: no scrap, no loot, no heat).
    void clear() {
        if (m_em) for (const Dummy& d : m_dummies) if (d.id) m_em->destroyEntityById(d.id);
        m_dummies.clear();
        m_t = 0.f;
    }

private:
    static constexpr float kHp = 100000.f;
    struct Hit { float t, dmg; };
    struct Dummy {
        uint32_t id = 0;
        sf::Vector2f home;
        std::string label;
        float radius = 30.f;
        std::deque<Hit> hits;
        float dps = 0.f, peak = 0.f, total = 0.f;
    };

    void start(size_t pi) {
        const auto& tf = m_em->transforms[pi];
        const float r = (tf.rotation - 90.f) * 3.14159f / 180.f;
        const sf::Vector2f dir(std::cos(r), std::sin(r)), side(-dir.y, dir.x);
        m_t = 0.f;
        // Inside the screen (about 500 px is visible above the ship): 260 px ahead, 340 px apart.
        struct Row { const char* key; const char* label; float side; float radius; };
        const Row rows[3] = { { "WARDOG", "SMALL", -340.f, 22.f }, { "RAIDER", "MEDIUM", 0.f, 32.f }, { "BARGE", "LARGE", 360.f, 70.f } };
        for (const Row& row : rows) {
            Dummy d;
            d.home = tf.position + dir * 260.f + side * row.side;
            d.label = row.label;
            d.radius = row.radius;
            d.id = m_spawn ? m_spawn(row.key, d.home) : 0;
            const size_t j = d.id ? m_em->getEntityIndex(d.id) : (size_t)-1;
            if (j == (size_t)-1) continue;
            m_em->healths[j].maxHp = kHp;
            m_em->healths[j].currentHp = kHp;
            m_em->healths[j].stunTimer = 1000.f;
            m_em->enemies[j].dummy = true;
            m_dummies.push_back(d);
        }
    }

    EntityManager* m_em = nullptr;
    sf::RenderWindow* m_window = nullptr;
    const sf::Font* m_font = nullptr;
    uint32_t m_playerId = 0;
    SpawnFn m_spawn;
    bool m_toggle = false;
    std::vector<Dummy> m_dummies;
    float m_t = 0.f;
};
