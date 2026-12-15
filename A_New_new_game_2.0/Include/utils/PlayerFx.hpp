/**
 * @file PlayerFx.hpp
 * @brief Stage 7.3: what the player's gear and consumables LOOK like in flight.
 *
 * Pure visuals, no gameplay: InventorySystem owns one, calls update() every
 * frame and draw() in world space (after the ships).
 *
 *  - DEFLECTOR BUBBLE. A circle round the hull, drawn only when there is a
 *    reason: it shows on a hit (only the arc facing the hit lights up), flashes
 *    and bursts when it breaks, flickers back in while it recharges, shows
 *    once when full, and otherwise fades out so the view stays clean. It is
 *    never a hitbox: the hull is. Dodges and parries never reach it (they
 *    never reach damagePlayer()).
 *  - SCRAP BULWARK. The same rules, drawn as welded scrap plates; every scrap
 *    cube welds a plate on with sparks; a break throws the scrap off.
 *  - CONSUMABLES. Repair kit: sparks and embers out of the hull. Drone worker:
 *    a deployed drone that lags behind, swings to new angles, and welds the
 *    hull with a sparking tool. Fusion cell: a cyan pulse, then a blue glow
 *    and motes while the boost lasts. Coolant flask: a full steam-heat
 *    exhaust. Corruption disruptor: violet lightning vented out of the ship,
 *    leaving small black holes where it lands.
 *
 * @version 7.3
 */
#pragma once

#include "core/EntityManager.hpp"
#include "utils/TermDraw.hpp"
#include <SFML/Graphics.hpp>
#include <cmath>
#include <random>
#include <vector>

class PlayerFx {
public:
    void reset() { *this = PlayerFx{}; }

    // ---- consumable triggers (InventorySystem::useAt) ----
    void onFusion() { m_fusionPulse = 0.f; m_fusionFresh = true; }
    void onCoolant() { m_coolantT = 1.4f; m_coolantFresh = true; }
    void onDisruptor() { m_disruptT = 1.6f; m_disruptFresh = true; }

    void update(float dt, EntityManager& em, size_t pi) {
        m_time += dt;
        if (pi == (size_t)-1 || pi >= em.players.size()) { em.shieldEvts.clear(); m_droneOn = false; return; }
        auto& ps = em.players[pi];
        const sf::Vector2f c = em.transforms[pi].position;
        const float R = hullR(em, pi);
        m_c = c;
        m_R = R;
        m_rot = em.transforms[pi].rotation;
        auto& P = em.particles;

        // ================= DEFLECTOR / BULWARK =================
        const int kind = ps.gear.shieldCap > 0.f ? ps.gear.shieldKind : 0;
        m_kind = kind;
        const float frac = kind ? std::clamp(ps.shield / ps.gear.shieldCap, 0.f, 1.f) : 0.f;
        if (kind != m_lastKind) { m_vis = kind ? 1.f : 0.f; m_hold = 1.0f; m_lastKind = kind; m_lastFrac = frac; }
        for (const auto& ev : em.shieldEvts) {
            if (!kind) continue;
            m_arcs.push_back({ ev.angle, 0.f });
            m_vis = std::max(m_vis, 0.85f);
            m_hold = std::max(m_hold, 0.35f);
            if (ev.kind == EntityManager::ShieldEvt::BREAK) shieldBreak(em, c, R, kind);
            else hitSparks(em, c + dirOf(ev.angle) * shieldR(), ev.angle, kind);
        }
        em.shieldEvts.clear();
        if (kind) {
            const bool rising = frac > m_lastFrac + 1e-4f;
            if (kind == 1) {
                if (rising && frac < 0.999f) m_recharging = 0.25f;          // flicker back in
                if (rising && frac >= 0.999f && m_lastFrac < 0.999f) { m_vis = 1.f; m_hold = 0.5f; m_fullFlash = 0.35f; }
            }
            else if (rising) {                                                // a scrap cube welded on
                const float ang = rnd(0.f, 6.2832f);
                weldSparks(em, c + dirOf(ang) * shieldR(), ang);
                m_welds.push_back({ ang, 0.f });
                m_vis = std::max(m_vis, 0.7f);
                m_hold = std::max(m_hold, 0.3f);
            }
        }
        m_lastFrac = frac;
        m_frac = frac;
        if (m_hold > 0.f) m_hold -= dt;
        else m_vis = std::max(0.f, m_vis - dt / 1.4f);                       // fades: a clean view
        if (m_recharging > 0.f) m_recharging -= dt;
        if (m_fullFlash > 0.f) m_fullFlash -= dt;
        for (size_t i = m_arcs.size(); i-- > 0;) { m_arcs[i].t += dt; if (m_arcs[i].t > 0.45f) { m_arcs[i] = m_arcs.back(); m_arcs.pop_back(); } }
        for (size_t i = m_welds.size(); i-- > 0;) { m_welds[i].t += dt; if (m_welds[i].t > 0.6f) { m_welds[i] = m_welds.back(); m_welds.pop_back(); } }

        // ================= REPAIR KIT =================
        if (ps.repairing) {
            for (int k = 0; k < 2; ++k) {                    // sparks: bright, fast, short
                const float a = rnd(0.f, 6.2832f);
                const sf::Vector2f o = c + dirOf(a) * rnd(0.f, R * 0.7f);
                P.push_back({ o, dirOf(a + rnd(-0.6f, 0.6f)) * rnd(140.f, 320.f), rnd(0.f, 1.f) < 0.5f ? sf::Color(255, 246, 200) : sf::Color(255, 214, 0), 0.18f, 0.18f, rnd(1.5f, 2.6f) });
            }
            if (std::rand() % 3 == 0) {                      // embers: orange, slow, drifting
                const float a = rnd(0.f, 6.2832f);
                P.push_back({ c + dirOf(a) * rnd(0.f, R * 0.6f), dirOf(a) * rnd(30.f, 80.f), sf::Color(255, 138, 26, 230), 0.8f, 0.8f, rnd(2.f, 3.2f) });
            }
            if (std::rand() % 14 == 0) em.spawnShockRing(c + dirOf(rnd(0.f, 6.2832f)) * R * 0.4f, 2.f, 14.f, 0.12f, sf::Color(255, 220, 140), 2.f, 220.f);
        }

        // ================= DRONE WORKER =================
        updateDrone(dt, em, pi, ps.droneHealLeft > 0.f);

        // ================= FUSION CELL =================
        if (m_fusionFresh) {
            m_fusionFresh = false;
            em.spawnShockRing(c, R, R + 120.f, 0.45f, sf::Color(40, 245, 255), 6.f, 240.f);
            em.spawnShockRing(c, R * 0.5f, R + 70.f, 0.30f, sf::Color(184, 248, 255), 3.f, 220.f);
            em.spawnScreenFlash(sf::Color(40, 245, 255), 0.18f, 35.f);
            for (int k = 0; k < 26; ++k) {
                const float a = rnd(0.f, 6.2832f);
                P.push_back({ c + dirOf(a) * R * 0.5f, dirOf(a) * rnd(160.f, 340.f), sf::Color(120, 250, 255, 240), 0.35f, 0.35f, rnd(2.f, 3.5f) });
            }
        }
        m_boost = ps.regenBoostTimer > 0.f ? std::min(1.f, ps.regenBoostTimer / 1.f) : 0.f;
        if (m_boost > 0.f) {
            m_fusionPulse += dt;
            if (m_fusionPulse > 0.9f) { m_fusionPulse = 0.f; em.spawnShockRing(c, R * 0.8f, R + 40.f, 0.5f, sf::Color(40, 245, 255), 2.f, 110.f * m_boost); }
            if (std::rand() % 2 == 0) {
                const float a = rnd(0.f, 6.2832f);
                const sf::Vector2f o = c + dirOf(a) * rnd(R * 0.8f, R * 1.4f);
                P.push_back({ o, dirOf(a + 1.5708f) * rnd(30.f, 60.f) + dirOf(a) * 18.f, sf::Color(90, 230, 255, static_cast<uint8_t>(200 * m_boost)), 0.6f, 0.6f, rnd(1.6f, 2.6f) });
            }
        }

        // ================= COOLANT FLASK =================
        if (m_coolantT > 0.f) {
            const float back = (m_rot + 90.f) * 3.14159f / 180.f;       // the ship's stern
            const sf::Vector2f stern(std::cos(back), std::sin(back));
            if (m_coolantFresh) {
                m_coolantFresh = false;
                em.spawnShockRing(c, R * 0.6f, R + 80.f, 0.3f, sf::Color(170, 230, 255), 5.f, 230.f);
                for (int k = 0; k < 24; ++k) {                       // the heat leaving: orange first
                    const float a = rnd(0.f, 6.2832f);
                    P.push_back({ c + dirOf(a) * R * 0.4f, dirOf(a) * rnd(120.f, 260.f), sf::Color(255, 138, 26, 230), 0.35f, 0.35f, rnd(2.5f, 4.f) });
                }
            }
            const float k = m_coolantT / 1.4f;
            const int n = 1 + static_cast<int>(4.f * k);
            for (int i = 0; i < n; ++i) {                            // steam: big, pale, venting aft and out
                const float spread = rnd(-1.f, 1.f);
                const sf::Vector2f dir = rnd(0.f, 1.f) < 0.65f
                    ? sf::Vector2f(stern.x - stern.y * spread * 0.7f, stern.y + stern.x * spread * 0.7f)
                    : dirOf(rnd(0.f, 6.2832f));
                const float life = rnd(0.5f, 0.9f);
                const uint8_t g = static_cast<uint8_t>(rnd(205.f, 245.f));
                P.push_back({ c + dir * R * 0.5f, dir * rnd(90.f, 240.f) * (0.5f + k), sf::Color(g, g, static_cast<uint8_t>(std::min(255, g + 10)), static_cast<uint8_t>(150 + 80 * k)), life, life, rnd(5.f, 10.f) });
            }
            m_coolantT -= dt;
        }

        // ================= CORRUPTION DISRUPTOR =================
        if (m_disruptT > 0.f) {
            if (m_disruptFresh) {
                m_disruptFresh = false;
                em.spawnShockRing(c, R * 0.5f, R + 140.f, 0.45f, sf::Color(180, 108, 255), 6.f, 240.f);
                em.spawnScreenFlash(sf::Color(106, 53, 168), 0.2f, 40.f);
            }
            m_boltT -= dt;
            if (m_boltT <= 0.f) {
                m_boltT = rnd(0.06f, 0.12f);
                const float a = rnd(0.f, 6.2832f);
                const sf::Vector2f end = c + dirOf(a) * rnd(R + 70.f, R + 190.f);
                m_bolts.push_back({ a, end, 0.f });
                m_holes.push_back({ end, 0.f, rnd(7.f, 13.f) });
            }
            if (std::rand() % 2 == 0) {                              // the Void vented out, like an air flow
                const float a = rnd(0.f, 6.2832f);
                P.push_back({ c + dirOf(a) * R * 0.6f, dirOf(a) * rnd(80.f, 180.f), std::rand() % 2 ? sf::Color(106, 53, 168, 220) : sf::Color(26, 14, 42, 230), 0.6f, 0.6f, rnd(3.f, 5.f) });
            }
            m_disruptT -= dt;
        }
        for (size_t i = m_bolts.size(); i-- > 0;) { m_bolts[i].t += dt; if (m_bolts[i].t > 0.16f) { m_bolts[i] = m_bolts.back(); m_bolts.pop_back(); } }
        for (size_t i = m_holes.size(); i-- > 0;) {
            Hole& h = m_holes[i];
            h.t += dt;
            if (std::rand() % 3 == 0) {                               // matter spiralling in
                const float a = rnd(0.f, 6.2832f);
                const sf::Vector2f o = h.pos + dirOf(a) * h.r * 2.6f;
                P.push_back({ o, (h.pos - o) * 2.2f + dirOf(a + 1.5708f) * 40.f, sf::Color(180, 108, 255, 220), 0.4f, 0.4f, 2.f });
            }
            if (h.t > 1.1f) { m_holes[i] = m_holes.back(); m_holes.pop_back(); }
        }
    }

    void draw(sf::RenderTarget& t) {
        tdraw::Batch b, add;
        drawShield(b, add);
        drawDrone(b, add);
        // fusion glow over the hull (additive: the ship itself glows blue)
        if (m_boost > 0.f) {
            const float p = 0.75f + 0.25f * std::sin(m_time * 6.f);
            disc(add, m_c, m_R * 1.25f, sf::Color(20, 120, 160, static_cast<uint8_t>(90 * m_boost * p)));
            disc(add, m_c, m_R * 0.8f, sf::Color(30, 160, 200, static_cast<uint8_t>(70 * m_boost * p)));
        }
        // disruptor bolts and the black holes they leave
        for (const Hole& h : m_holes) {
            const float u = h.t / 1.1f;
            const float rr = h.r * (u < 0.2f ? u / 0.2f : 1.f - std::max(0.f, (u - 0.7f) / 0.3f));
            disc(add, h.pos, rr * 2.4f, sf::Color(90, 40, 150, 90));
            disc(b, h.pos, rr, sf::Color(4, 2, 8, 255));
            b.ring(h.pos, rr + 1.5f, 2.f, sf::Color(180, 108, 255, 230), 18);
            const float sw = m_time * 7.f + h.r;
            for (int k = 0; k < 3; ++k) {
                const float a = sw + k * 2.094f;
                b.line(h.pos + dirOf(a) * rr * 1.2f, h.pos + dirOf(a + 0.9f) * rr * 2.0f, 1.5f, sf::Color(232, 216, 255, 170));
            }
        }
        for (const Bolt& bo : m_bolts) {
            const float al = 1.f - bo.t / 0.16f;
            const sf::Vector2f a = m_c + dirOf(bo.ang) * m_R * 0.5f;
            std::mt19937 r(static_cast<unsigned>(m_time * 40.f) + static_cast<unsigned>(bo.ang * 100.f));
            std::uniform_real_distribution<float> U(-1.f, 1.f);
            sf::Vector2f prev = a;
            const sf::Vector2f d = bo.end - a;
            const float L = std::sqrt(d.x * d.x + d.y * d.y);
            const sf::Vector2f n(-d.y / L, d.x / L);
            const int segs = 8;
            for (int k = 1; k <= segs; ++k) {
                const float u = static_cast<float>(k) / segs;
                const sf::Vector2f p = (k == segs) ? bo.end : a + d * u + n * (U(r) * 12.f);
                add.line(prev, p, 7.f, sf::Color(106, 53, 168, static_cast<uint8_t>(150 * al)));
                b.line(prev, p, 2.2f, sf::Color(232, 216, 255, static_cast<uint8_t>(255 * al)));
                prev = p;
            }
        }
        sf::RenderStates rs;
        rs.blendMode = sf::BlendAdd;
        add.drawWith(t, rs);
        b.draw(t);
    }

private:
    struct Arc { float ang, t; };
    struct Bolt { float ang; sf::Vector2f end; float t; };
    struct Hole { sf::Vector2f pos; float t, r; };

    static float rnd(float a, float b) { return a + (b - a) * (std::rand() % 10001) / 10000.f; }
    static sf::Vector2f dirOf(float a) { return { std::cos(a), std::sin(a) }; }
    static float hullR(EntityManager& em, size_t pi) {
        float r = pi < em.healths.size() ? em.healths[pi].visualRadius : 0.f;
        return r > 4.f ? r : 26.f;
    }
    float shieldR() const { return m_R * 1.35f + 10.f; }

    static void disc(tdraw::Batch& b, sf::Vector2f c, float r, sf::Color col, int segs = 20) {
        for (int i = 0; i < segs; ++i) {
            const float a0 = 6.2832f * i / segs, a1 = 6.2832f * (i + 1) / segs;
            b.tri(c, c + dirOf(a0) * r, c + dirOf(a1) * r, col);
        }
    }
    static void arc(tdraw::Batch& b, sf::Vector2f c, float r, float a0, float a1, float w, sf::Color col, int segs = 10) {
        for (int i = 0; i < segs; ++i) {
            const float u0 = a0 + (a1 - a0) * i / segs, u1 = a0 + (a1 - a0) * (i + 1) / segs;
            b.line(c + dirOf(u0) * r, c + dirOf(u1) * r, w, col);
        }
    }

    // ---- the bubble ----
    void drawShield(tdraw::Batch& b, tdraw::Batch& add) {
        if (!m_kind) return;
        const float SR = shieldR();
        float vis = m_vis;
        if (m_kind == 1 && m_recharging > 0.f && m_frac < 0.999f)          // flickering back in, faint
            vis = std::max(vis, (0.15f + 0.35f * m_frac) * (std::rand() % 4 == 0 ? 0.2f : 1.f));
        if (m_kind == 1) {
            const sf::Color c(40, 245, 255);
            if (vis > 0.01f) {
                const uint8_t aw = static_cast<uint8_t>(40 * vis), al = static_cast<uint8_t>(160 * vis);
                disc(add, m_c, SR, sf::Color(10, 70, 84, aw), 32);
                b.ring(m_c, SR, 2.f, sf::Color(c.r, c.g, c.b, al), 48);
                for (int k = 0; k < 6; ++k) {                             // faint hex facets on the bubble
                    const float a = k * 1.0472f + m_time * 0.3f;
                    b.line(m_c + dirOf(a) * SR * 0.92f, m_c + dirOf(a + 0.5f) * SR * 0.92f, 1.f, sf::Color(c.r, c.g, c.b, static_cast<uint8_t>(60 * vis)));
                }
            }
            if (m_fullFlash > 0.f) {
                const float u = m_fullFlash / 0.35f;
                b.ring(m_c, SR + (1.f - u) * 10.f, 3.f, sf::Color(184, 248, 255, static_cast<uint8_t>(200 * u)), 48);
            }
            for (const Arc& a : m_arcs) {                                 // only the side that took it
                const float u = 1.f - a.t / 0.45f;
                arc(add, m_c, SR, a.ang - 0.65f, a.ang + 0.65f, 12.f, sf::Color(40, 200, 230, static_cast<uint8_t>(150 * u)), 12);
                arc(b, m_c, SR, a.ang - 0.5f, a.ang + 0.5f, 3.5f, sf::Color(220, 252, 255, static_cast<uint8_t>(255 * u)), 12);
                arc(b, m_c, SR - 5.f, a.ang - 0.3f, a.ang + 0.3f, 1.5f, sf::Color(40, 245, 255, static_cast<uint8_t>(200 * u)), 8);
            }
        }
        else {
            // Scrap Bulwark: welded plates on a ring; as many as it has scrap
            const int plates = 12;
            const int on = static_cast<int>(std::ceil(m_frac * plates));
            for (int i = 0; i < plates; ++i) {
                const float a = i * 6.2832f / plates + 0.13f;
                float lit = vis;
                for (const Arc& h : m_arcs) {
                    float d = std::fabs(std::remainder(a - h.ang, 6.2832f));
                    if (d < 0.7f) lit = std::max(lit, 1.f - h.t / 0.45f);
                }
                for (const Arc& w : m_welds) {
                    float d = std::fabs(std::remainder(a - w.ang, 6.2832f));
                    if (d < 0.5f) lit = std::max(lit, 1.f - w.t / 0.6f);
                }
                if (i >= on || lit < 0.02f) continue;
                const float a0 = a - 0.22f, a1 = a + 0.22f;
                const sf::Vector2f p0 = m_c + dirOf(a0) * (SR - 4.f), p1 = m_c + dirOf(a1) * (SR - 4.f);
                const sf::Vector2f p2 = m_c + dirOf(a1) * (SR + 4.f), p3 = m_c + dirOf(a0) * (SR + 4.f);
                const sf::Color fill = (i % 3 == 0) ? sf::Color(125, 140, 162, static_cast<uint8_t>(230 * lit)) : sf::Color(156, 74, 38, static_cast<uint8_t>(230 * lit));
                b.tri(p0, p1, p2, fill);
                b.tri(p0, p2, p3, fill);
                b.loop({ p0, p1, p2, p3 }, 1.2f, sf::Color(230, 221, 200, static_cast<uint8_t>(200 * lit)));
                b.rect(m_c.x + std::cos(a) * SR - 1.f, m_c.y + std::sin(a) * SR - 1.f, 2.f, 2.f, sf::Color(255, 214, 0, static_cast<uint8_t>(220 * lit)));
            }
        }
    }

    void hitSparks(EntityManager& em, sf::Vector2f at, float ang, int kind) {
        const sf::Color c = kind == 1 ? sf::Color(184, 248, 255) : sf::Color(255, 214, 120);
        for (int k = 0; k < 8; ++k)
            em.particles.push_back({ at, dirOf(ang + rnd(-0.9f, 0.9f)) * rnd(120.f, 300.f), c, 0.2f, 0.2f, rnd(1.6f, 2.6f) });
    }

    void weldSparks(EntityManager& em, sf::Vector2f at, float ang) {
        for (int k = 0; k < 12; ++k)
            em.particles.push_back({ at, dirOf(ang + rnd(-1.4f, 1.4f)) * rnd(80.f, 260.f), k % 3 ? sf::Color(255, 214, 0) : sf::Color(255, 246, 200), 0.22f, 0.22f, rnd(1.4f, 2.4f) });
        em.spawnShockRing(at, 2.f, 12.f, 0.15f, sf::Color(255, 220, 140), 2.f, 230.f);
    }

    void shieldBreak(EntityManager& em, sf::Vector2f c, float R, int kind) {
        const float SR = shieldR();
        em.addTrauma(0.18f);
        if (kind == 1) {
            em.spawnShockRing(c, SR, SR + 90.f, 0.35f, sf::Color(184, 248, 255), 7.f, 255.f);
            em.spawnScreenFlash(sf::Color(40, 245, 255), 0.14f, 55.f);
            for (int k = 0; k < 36; ++k) {                                      // the bubble in shards
                const float a = rnd(0.f, 6.2832f);
                em.particles.push_back({ c + dirOf(a) * SR, dirOf(a) * rnd(120.f, 360.f), k % 2 ? sf::Color(40, 245, 255) : sf::Color(220, 252, 255), 0.4f, 0.4f, rnd(2.f, 4.f) });
            }
        }
        else {
            em.spawnShockRing(c, SR * 0.8f, SR + 60.f, 0.3f, sf::Color(255, 170, 90), 5.f, 230.f);
            for (int k = 0; k < 30; ++k) {                                      // the scrap thrown off
                const float a = rnd(0.f, 6.2832f);
                const int pick = std::rand() % 3;
                const sf::Color col = pick == 0 ? sf::Color(156, 74, 38) : pick == 1 ? sf::Color(125, 140, 162) : sf::Color(200, 70, 55);
                const float life = rnd(0.5f, 0.9f);
                em.particles.push_back({ c + dirOf(a) * SR, dirOf(a) * rnd(90.f, 260.f), col, life, life, rnd(3.f, 6.f) });
            }
            for (int k = 0; k < 14; ++k) {
                const float a = rnd(0.f, 6.2832f);
                em.particles.push_back({ c + dirOf(a) * SR, dirOf(a) * rnd(160.f, 380.f), sf::Color(255, 214, 0), 0.25f, 0.25f, 2.f });
            }
        }
        (void)R;
    }

    // ---- the drone worker ----
    void updateDrone(float dt, EntityManager& em, size_t pi, bool healing) {
        const sf::Vector2f c = m_c;
        if (healing && !m_droneOn) {                                           // deployed out of the hull
            m_droneOn = true; m_droneBack = false;
            m_dPos = c; m_dVel = { 0.f, 0.f };
            m_dAng = rnd(0.f, 6.2832f); m_dAngT = 0.f; m_dWant = m_dAng;
            em.spawnShockRing(c, 4.f, 26.f, 0.2f, sf::Color(80, 240, 130), 2.f, 200.f);
        }
        if (!m_droneOn) return;
        if (!healing) m_droneBack = true;
        // it picks a new angle round the ship now and then, and swings there
        m_dAngT -= dt;
        if (m_dAngT <= 0.f) { m_dAngT = rnd(1.0f, 2.0f); m_dWant = m_dAng + rnd(-2.2f, 2.2f); }
        m_dAng += (m_dWant - m_dAng) * std::min(1.f, dt * 1.6f);
        const float orbit = m_R * 1.3f + 42.f;
        const sf::Vector2f target = m_droneBack ? c : c + dirOf(m_dAng) * orbit;
        // a spring with drag: it lags when the ship moves and is dragged after it
        const sf::Vector2f acc = (target - m_dPos) * 26.f - m_dVel * 7.f;
        m_dVel += acc * dt;
        const float sp = std::sqrt(m_dVel.x * m_dVel.x + m_dVel.y * m_dVel.y);
        if (sp > 900.f) m_dVel *= 900.f / sp;
        m_dPos += m_dVel * dt;
        m_dTilt = std::clamp(m_dVel.x * 0.0025f, -0.6f, 0.6f);
        if (m_droneBack) {
            const sf::Vector2f d = c - m_dPos;
            if (d.x * d.x + d.y * d.y < 14.f * 14.f) { m_droneOn = false; em.spawnShockRing(c, 4.f, 20.f, 0.18f, sf::Color(80, 240, 130), 2.f, 180.f); return; }
            return;
        }
        // the weld: tool tip to a point on the hull, sparks and embers there
        const sf::Vector2f to = c - m_dPos;
        const float L = std::max(1.f, std::sqrt(to.x * to.x + to.y * to.y));
        m_dFace = to / L;
        m_weldAt = c - m_dFace * m_R * 0.55f + sf::Vector2f(rnd(-3.f, 3.f), rnd(-3.f, 3.f));
        auto& P = em.particles;
        for (int k = 0; k < 2; ++k) {
            const float a = std::atan2(-m_dFace.y, -m_dFace.x) + rnd(-1.4f, 1.4f);
            P.push_back({ m_weldAt, dirOf(a) * rnd(120.f, 300.f) + em.transforms[pi].velocity, k ? sf::Color(255, 246, 200) : sf::Color(255, 214, 0), 0.16f, 0.16f, rnd(1.4f, 2.2f) });
        }
        if (std::rand() % 3 == 0)
            P.push_back({ m_weldAt, dirOf(rnd(0.f, 6.2832f)) * rnd(20.f, 60.f) + em.transforms[pi].velocity * 0.6f, sf::Color(255, 138, 26, 230), 0.7f, 0.7f, rnd(2.f, 3.f) });
    }

    void drawDrone(tdraw::Batch& b, tdraw::Batch& add) {
        if (!m_droneOn) return;
        const sf::Vector2f p = m_dPos;
        const sf::Vector2f f = m_dFace, s(-f.y, f.x);
        const float tilt = m_dTilt;
        // rotor arms and spinning blades (their blur)
        for (int side = -1; side <= 1; side += 2) {
            const sf::Vector2f hub = p + s * (19.f * side) - f * 4.f;
            b.line(p, hub, 4.f, sf::Color(125, 140, 162));
            const float sp = m_time * 40.f * side;
            add.ring(hub, 11.f, 2.5f, sf::Color(214, 222, 232, 60), 16);
            b.line(hub + dirOf(sp) * 11.f, hub - dirOf(sp) * 11.f, 2.f, sf::Color(214, 222, 232, 220));
            b.rect(hub.x - 1.5f, hub.y - 1.5f, 3.f, 3.f, sf::Color(214, 222, 232));
        }
        // the body: a small hex, banking with its drift
        std::vector<sf::Vector2f> hex;
        for (int k = 0; k < 6; ++k) {
            const float a = std::atan2(f.y, f.x) + k * 1.0472f + tilt * 0.3f;
            hex.push_back(p + dirOf(a) * 12.f * (k % 3 == 0 ? 1.2f : 1.f));
        }
        b.fan(hex, sf::Color(59, 71, 89));
        b.loop(hex, 2.f, sf::Color(214, 222, 232));
        b.rect(p.x - 3.f, p.y - 3.f, 6.f, 6.f, sf::Color(40, 245, 255));
        b.rect(p.x - 3.f, p.y - 3.f, 2.f, 2.f, sf::Color(184, 248, 255));
        // the tool arm and the weld
        if (!m_droneBack) {
            const sf::Vector2f tip = p + f * 22.f;
            b.line(p + f * 9.f, p + f * 16.f + s * 4.f, 3.f, sf::Color(125, 140, 162));
            b.line(p + f * 16.f + s * 4.f, tip, 2.5f, sf::Color(169, 181, 197));
            const float fl = 0.6f + 0.4f * std::sin(m_time * 60.f);
            add.line(tip, m_weldAt, 6.f, sf::Color(255, 160, 40, static_cast<uint8_t>(120 * fl)));
            b.line(tip, m_weldAt, 1.6f, sf::Color(255, 246, 200, static_cast<uint8_t>(230 * fl)));
            disc(add, m_weldAt, 6.f * fl + 3.f, sf::Color(255, 200, 90, 160), 10);
        }
    }

    // state
    float m_time = 0.f;
    sf::Vector2f m_c;
    float m_R = 26.f, m_rot = 0.f;
    // shield
    int   m_kind = 0, m_lastKind = 0;
    float m_vis = 0.f, m_hold = 0.f, m_frac = 0.f, m_lastFrac = 0.f, m_recharging = 0.f, m_fullFlash = 0.f;
    std::vector<Arc> m_arcs, m_welds;
    // drone
    bool  m_droneOn = false, m_droneBack = false;
    sf::Vector2f m_dPos, m_dVel, m_dFace{ 0.f, -1.f }, m_weldAt;
    float m_dAng = 0.f, m_dWant = 0.f, m_dAngT = 0.f, m_dTilt = 0.f;
    // consumables
    float m_boost = 0.f, m_fusionPulse = 0.f, m_coolantT = 0.f, m_disruptT = 0.f, m_boltT = 0.f;
    bool  m_fusionFresh = false, m_coolantFresh = false, m_disruptFresh = false;
    std::vector<Bolt> m_bolts;
    std::vector<Hole> m_holes;
};
