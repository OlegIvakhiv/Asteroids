/**
 * @file FiringRange.hpp
 * @brief Dev firing range (stage 6.8a): target drones for measuring guns.
 *
 * ARMORY tab -> FIRING RANGE. Four target hulls appear ahead of the ship at
 * 300 / 600 / 1000 / 1500 px; the 600 and 1500 ones strafe side to side.
 * They never act (held in a stun), never move off their line, never die: every
 * frame the damage they took is booked and their hull is put back.
 *
 * Readouts:
 *   - over each target: its range band, DPS over the last second, total;
 *   - a panel: per target DPS, peak DPS and total, and the LONGEST HIT
 *     (the furthest the ship was from a target when a hit landed, last 5 s).
 *
 * Press FIRING RANGE again to clear it. Flying more than 6000 px away from the
 * range clears it too. Targets are removed at the end of the frame (SystemManager
 * calls update() there), never mid-iteration.
 *
 * @author Oleg Ivakhiv
 * @version 1.0 (stage 6.8a)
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

class FiringRange {
public:
    using SpawnFn = std::function<uint32_t(const std::string&, sf::Vector2f)>;

    void init(EntityManager* em, sf::RenderWindow* win, uint32_t playerId, SpawnFn spawn) {
        // A new run: the old targets went with the old world (ids restart).
        m_targets.clear();
        m_reach.clear();
        m_em = em;
        m_window = win;
        m_playerId = playerId;
        m_spawn = std::move(spawn);
        m_toggle = false;
    }
    void setFont(const sf::Font* f) { m_font = f; }

    /// The ARMORY button: on if off, off if on. Acts at the next update().
    void requestToggle() { m_toggle = true; }
    bool active() const { return !m_targets.empty(); }

    /// End of frame. Spawns, books damage, holds the targets on their lines.
    void update(float dt) {
        if (!m_em) return;
        const size_t pi = m_em->getEntityIndex(m_playerId);
        if (m_toggle) {
            m_toggle = false;
            if (active()) clear();
            else if (pi != (size_t)-1) start(pi);
        }
        if (!active()) return;
        if (pi == (size_t)-1) { clear(); return; }
        m_t += dt;
        const sf::Vector2f pp = m_em->transforms[pi].position;
        {
            const sf::Vector2f d = pp - m_centre;
            if (d.x * d.x + d.y * d.y > 6000.f * 6000.f) { clear(); return; }
        }
        const sf::Vector2f side(-m_dir.y, m_dir.x);
        for (Target& t : m_targets) {
            const size_t j = m_em->getEntityIndex(t.id);
            if (j == (size_t)-1 || j >= m_em->healths.size()) { t.id = 0; continue; }
            auto& hp = m_em->healths[j];
            const float took = std::max(0.f, kHp - hp.currentHp);
            if (took > 0.f) {
                t.hits.push_back({ m_t, took });
                t.total += took;
                const sf::Vector2f d = m_em->transforms[j].position - pp;
                m_reach.push_back({ m_t, std::sqrt(d.x * d.x + d.y * d.y) });
            }
            hp.maxHp = kHp;
            hp.currentHp = kHp;
            hp.stunTimer = 1000.f;      // never acts (burns still tick and count)
            while (!t.hits.empty() && t.hits.front().t < m_t - 1.f) t.hits.pop_front();
            float s = 0.f;
            for (const auto& h : t.hits) s += h.dmg;
            t.dps = s;
            t.peak = std::max(t.peak, s);
            // Hold the line: a strafe or nothing. Velocity too, so a seeker
            // or a beam sees a target that really moves.
            const float off = t.amp * std::sin(m_t * t.w + t.phase);
            const float vel = t.amp * t.w * std::cos(m_t * t.w + t.phase);
            const sf::Vector2f p = t.home + side * off;
            if (b2Body_IsValid(m_em->physics[j].bodyId)) {
                b2Body_SetTransform(m_em->physics[j].bodyId, { p.x / SCALE, p.y / SCALE }, b2Body_GetRotation(m_em->physics[j].bodyId));
                b2Body_SetLinearVelocity(m_em->physics[j].bodyId, { side.x * vel / SCALE, side.y * vel / SCALE });
                b2Body_SetAngularVelocity(m_em->physics[j].bodyId, 0.f);
            }
            m_em->transforms[j].position = p;
        }
        while (!m_reach.empty() && m_reach.front().t < m_t - 5.f) m_reach.pop_front();
    }

    /// Labels over the targets (world view).
    void drawWorld() {
        if (!active() || !m_window || !m_font) return;
        char b[64];
        for (const Target& t : m_targets) {
            const size_t j = t.id ? m_em->getEntityIndex(t.id) : (size_t)-1;
            if (j == (size_t)-1) continue;
            const sf::Vector2f p = m_em->transforms[j].position;
            std::snprintf(b, sizeof b, "%.0f PX%s", t.dist, t.amp > 0.f ? " STRAFE" : "");
            ui::label(*m_window, m_font, p.x - 60.f, p.y + 46.f, b, 14, sf::Color(255, 120, 90), 1.5f);
            std::snprintf(b, sizeof b, "%.0f DPS  %.0f TOTAL", t.dps, t.total);
            ui::label(*m_window, m_font, p.x - 60.f, p.y + 66.f, b, 14, t.dps > 0.f ? ui::TEXT : sf::Color(130, 138, 150), 1.5f);
        }
    }

    /// The panel (HUD view).
    void drawHud() {
        if (!active() || !m_window || !m_font) return;
        const float x = 760.f, y = 96.f, w = 400.f;
        ui::fill(*m_window, x, y, w, 30.f + 18.f * (m_targets.size() + 1), sf::Color(8, 12, 18, 220));
        ui::fill(*m_window, x, y, w, 2.f, sf::Color(255, 120, 90));
        ui::label(*m_window, m_font, x + 10.f, y + 8.f, "FIRING RANGE // DEV", 12, sf::Color(255, 120, 90), 1.5f);
        char b[96];
        float yy = y + 28.f;
        for (const Target& t : m_targets) {
            std::snprintf(b, sizeof b, "%5.0f PX%s  DPS %4.0f  PEAK %4.0f  TOTAL %6.0f", t.dist, t.amp > 0.f ? "*" : " ", t.dps, t.peak, t.total);
            ui::label(*m_window, m_font, x + 10.f, yy, b, 11, ui::TEXT, 1.2f);
            yy += 18.f;
        }
        float far = 0.f;
        for (const auto& r : m_reach) far = std::max(far, r.d);
        std::snprintf(b, sizeof b, "LONGEST HIT (5 S) %.0f PX     * STRAFING", far);
        ui::label(*m_window, m_font, x + 10.f, yy, b, 11, ui::AMBER, 1.2f);
    }

    /// Where the ship stood when the range went up (test harness).
    sf::Vector2f origin() const { return m_origin; }

    /// Where target `i` is now (test harness), or false.
    bool targetPos(int i, sf::Vector2f& out) const {
        if (i < 0 || i >= static_cast<int>(m_targets.size())) return false;
        const size_t j = m_targets[i].id ? m_em->getEntityIndex(m_targets[i].id) : (size_t)-1;
        if (j == (size_t)-1) return false;
        out = m_em->transforms[j].position;
        return true;
    }

    /// One line per target, for the test harness.
    std::string dump() const {
        std::string s;
        char b[128];
        for (const Target& t : m_targets) {
            std::snprintf(b, sizeof b, "%.0fpx dps %.0f peak %.0f total %.0f | ", t.dist, t.dps, t.peak, t.total);
            s += b;
        }
        float far = 0.f;
        for (const auto& r : m_reach) far = std::max(far, r.d);
        std::snprintf(b, sizeof b, "longest %.0f", far);
        return s + b;
    }

    /// Remove the targets (they don't die: no scrap, no loot, no heat).
    void clear() {
        if (m_em) for (const Target& t : m_targets) if (t.id) m_em->destroyEntityById(t.id);
        m_targets.clear();
        m_reach.clear();
        m_t = 0.f;
    }

private:
    static constexpr float kHp = 100000.f;
    struct Hit { float t, dmg; };
    struct Reach { float t, d; };
    struct Target {
        uint32_t id = 0;
        sf::Vector2f home;
        float dist = 0.f, amp = 0.f, w = 0.f, phase = 0.f;
        std::deque<Hit> hits;
        float dps = 0.f, peak = 0.f, total = 0.f;
    };

    void start(size_t pi) {
        const auto& tf = m_em->transforms[pi];
        const float r = (tf.rotation - 90.f) * 3.14159f / 180.f;
        m_dir = { std::cos(r), std::sin(r) };
        m_origin = tf.position;
        m_centre = tf.position + m_dir * 900.f;
        m_t = 0.f;
        // distance, side offset (px; alternating, so no target shields
        // another), strafe amplitude (px), strafe period (s)
        const float rows[4][4] = { { 300.f, -170.f, 0.f, 1.f }, { 600.f, 260.f, 200.f, 2.6f },
                                   { 1000.f, -380.f, 0.f, 1.f }, { 1500.f, 420.f, 240.f, 3.4f } };
        const sf::Vector2f side(-m_dir.y, m_dir.x);
        for (int i = 0; i < 4; ++i) {
            Target t;
            t.dist = rows[i][0];
            t.amp = rows[i][2];
            t.w = 6.2832f / rows[i][3];
            t.phase = 0.9f * i;
            // `dist` is the real distance from the ship, offset included
            const float fwd = std::sqrt(std::max(0.f, t.dist * t.dist - rows[i][1] * rows[i][1]));
            t.home = tf.position + m_dir * fwd + side * rows[i][1];
            t.id = m_spawn ? m_spawn("RAIDER", t.home) : 0;
            const size_t j = t.id ? m_em->getEntityIndex(t.id) : (size_t)-1;
            if (j == (size_t)-1) continue;
            m_em->healths[j].maxHp = kHp;
            m_em->healths[j].currentHp = kHp;
            m_em->healths[j].stunTimer = 1000.f;
            m_targets.push_back(t);
        }
    }

    EntityManager* m_em = nullptr;
    sf::RenderWindow* m_window = nullptr;
    const sf::Font* m_font = nullptr;
    uint32_t m_playerId = 0;
    SpawnFn m_spawn;
    bool m_toggle = false;
    std::vector<Target> m_targets;
    std::deque<Reach> m_reach;
    sf::Vector2f m_dir{ 0.f, -1.f }, m_centre, m_origin;
    float m_t = 0.f;
};
