/**
 * @file InventoryScreen.hpp
 * @brief The inventory / equip screen (I): a window over the frozen game.
 *
 * ============================================================================
 * WHAT IT IS
 * ============================================================================
 * A compact window (7.0) over the frozen, shaded game (InventorySystem owns
 * it; SystemManager freezes the world while GameState::Inventory is up).
 *   - It slides up from the bottom of the screen; closing slides it away.
 *   - STATS / CRAFT / (ARMORY) and RUN RECORD are icon tabs OUTSIDE the
 *     window. Their panels slide out beside it and the window moves over to
 *     make room, so a panel never covers the ship, the slots or the hold.
 *   - The ship in the middle sways a little; the slots hang off the parts they
 *     fit, re-seated every opening, with data pulses running down the leads.
 *   - HOLD the mouse on an item for a second: a holographic card unfolds from
 *     a line with its big numbers (DPS and per shot for guns), rolls and the
 *     red / green comparison with what's fitted. RMB opens the actions the
 *     same way.
 *
 * ============================================================================
 * CONTROLS
 * ============================================================================
 *   DRAG       press an item and move: it follows the cursor; release on a slot
 *              to put it there (swaps if occupied), anywhere else to snap back.
 *   LMB        click to pick, click a slot to place, click the pick again to
 *              quick fit / take off (the 6.0 way still works).
 *   HOVER 1 S  the holographic item card (inventory.hover_delay).
 *   RMB        the action menu: EQUIP / TAKE OFF, USE, PUT ON BELT / MOVE TO
 *              HOLD, DIVIDE STACK (a slider), INFO (the big window), SCRAP
 *              (scrap + a material, 7.0), DROP.
 *   1-8        put the picked consumable on that belt slot.
 *   ESC        closes the top popup, then the screen. I closes the screen.
 * IN COMBAT the fitting is locked (the menu says why); the hold and belt sort.
 *
 * ============================================================================
 * COMPARISON
 * ============================================================================
 * Every item has rolled stats (ItemStats.hpp). Looking at an item -- dragged,
 * picked, in a popup or under the mouse -- the card, the STATS panel and the
 * Info window show what fitting it (or taking it off) would change, row by
 * row. Since 6.4 these are the ship's real numbers (thorns excepted).
 *
 * @author Oleg Ivakhiv
 * @version 2.0 (Stage 7.0)
 */

#pragma once

#include "ISystem.hpp"
#include "core/EntityManager.hpp"
#include "utils/Inventory.hpp"
#include "utils/ItemStats.hpp"
#include "utils/InputRegistry.hpp"
#include "utils/TerminalUI.hpp"
#include "utils/TermDraw.hpp"
#include "utils/ClassTuning.hpp"
#include "utils/LevelGen.hpp"
#include "utils/ZoneArchetypes.hpp"
#include "utils/UiPalette.hpp"
#include "utils/DevState.hpp"
#include <SFML/Graphics.hpp>
#include <sol/sol.hpp>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

class InventoryScreen {
public:
    /// USE from the menu: InventorySystem's belt logic. why = refusal text.
    using UseFn = std::function<bool(const inv::Loc&, std::string& why)>;
    /// DROP: where a dropped item goes (6.2: into the world).
    using DropFn = std::function<void(const inv::Item&)>;

    void init(const SystemContext& ctx) {
        m_em = ctx.em;
        m_lua = ctx.lua;
        m_window = ctx.window;
        m_playerEntityId = ctx.playerEntityId;
        m_level = ctx.level;
        m_zone = ctx.zone;
        m_ui.attach(ctx.window);
        m_ui.setDesignSize({ DW, DH });
    }
    void setFont(sf::Font* f) { m_font = f; m_ui.setFonts(f, nullptr); }
    void setRefs(inv::Inventory* inv, inv::RunLog* log, const ship::ShipDesign* d, const ship::Livery* lv, const std::string* name) {
        m_inv = inv; m_log = log; m_design = d; m_livery = lv; m_shipName = name;
    }
    void setUse(UseFn f) { m_useFn = std::move(f); }
    void setDrop(DropFn f) { m_dropFn = std::move(f); }
    /// Dev tools: the ARMORY tab shows while DevState::armory is on.
    void setDev(const DevState* d) { m_devState = d; }
    /// Open straight onto the armory (the dev menu's OPEN THE ARMORY).
    void showArmory() { m_leftOpen = true; m_leftPage = 2; }

    /// On the way in. Every opening seats the slots anew.
    void open(bool locked) {
        ++m_seed;
        m_sel = {}; m_press = {}; m_clickLoc = {};
        m_dragging = false; m_snapT = 0.f;
        closePopups();
        m_msg.clear(); m_msgT = 0.f;
        m_locked = locked;
        m_animT = 0.f; m_closing = false; m_closeT = 0.f;
        m_hoverLoc = {}; m_hoverT = 0.f;
        m_ui.primeInput();
        m_ui.resetReveal();
        m_prevLeft = sf::Mouse::isButtonPressed(sf::Mouse::Button::Left);
        if (m_inv) m_loadShown = 0.f;
        seatSlots();
        if (m_em) m_em->sfxUi("term.page.open");
    }

    /**
     * @brief One frame: input, then the window over the frozen world.
     * @return true once it has finished closing.
     */
    bool update(float realDt, float runTime, int sectorIndex, const std::string& closeKeyName) {
        if (!m_window || !m_inv || !m_inv->cat) return true;
        m_ui.begin(realDt);
        const float dt = std::clamp(realDt, 0.f, 0.1f);
        m_time += dt;
        m_inv->setCargoExtra(static_cast<int>(m_inv->totals()[inv::S_CARGO]));   // Cargo Racks (6.7)
        m_runTime = runTime;
        m_sector = sectorIndex;
        if (m_closing) m_closeT += dt; else m_animT += dt;
        m_menuT += dt; m_infoT += dt;
        if (m_snapT > 0.f) m_snapT = std::max(0.f, m_snapT - dt);
        if (m_msgT > 0.f) m_msgT -= dt;
        if (m_fabFlash > 0.f) m_fabFlash -= dt;
        tickCraft(dt);
        const float k = 1.f - std::exp(-14.f * dt);
        m_leftT += ((m_leftOpen ? 1.f : 0.f) - m_leftT) * k;
        m_rightT += ((m_rightOpen ? 1.f : 0.f) - m_rightT) * k;
        m_shiftT += ((m_leftOpen ? 1.f : (m_rightOpen ? -1.f : 0.f)) - m_shiftT) * k;
        m_loadShown += (m_inv->load() - m_loadShown) * (1.f - std::exp(-8.f * dt));

        // The mouse, in the window's own canvas coordinates.
        m_mouse = m_window->mapPixelToCoords(sf::Mouse::getPosition(*m_window), canvasView());
        m_dragPos += (m_mouse - m_dragPos) * std::min(1.f, dt * 28.f);

        if (!m_closing) {
            const bool esc = m_ui.keyEdge(sf::Keyboard::Key::Escape);
            const bool key = m_ui.keyEdge(keyFromName(closeKeyName));
            if (esc && !escPopup()) beginClose();
            else if (key) beginClose();
        }
        if (m_closing && m_closeT >= CLOSE_TIME) return true;

        // the ship's slow sway
        m_shipXf = tdraw::hullXf({ CX, CY }, -tdraw::PI * 0.5f + std::sin(m_time * 0.7f) * 0.025f, m_shipScale);

        if (interactive()) handleInput();
        else m_prevLeft = m_ui.leftDown();
        tickHover(dt);

        // The frozen game, shaded; the window's shadow; then the window.
        const float o = slide();
        m_window->setView(m_ui.uiView());
        m_ui.veil(0.42f * o);
        const R f = windowRect();
        ui::fill(*m_window, f.x + 14.f, f.y + 18.f, f.w, f.h, sf::Color(0, 0, 0, static_cast<std::uint8_t>(130 * o)));
        m_window->setView(canvasView());
        drawPanels();      // under the window's edge until they slide out
        drawScreen();
        m_window->setView(m_ui.uiView());
        drawFrame(o);
        return false;
    }

    bool closing() const { return m_closing; }

private:
    static constexpr float DW = 1920.f, DH = 1080.f;   ///< the screen (design units)
    // 7.0: the window's own canvas, drawn at SCALE. The side panels and their
    // icon tabs live outside it, in the same canvas units.
    static constexpr float CW = 1700.f, CH = 1020.f;
    static constexpr float SCALE = 0.845f;   ///< window + one panel + both tab columns fit 1920
    static constexpr float PW = 430.f, TABW = 56.f;
    static constexpr float PANEL_H = 900.f;    ///< the slide-outs' working height
    static constexpr float CARGO_X = 230.f, BELT_X = 910.f;
    static constexpr float HOLO_W = 440.f;

    // ---- palette (the mockup's) ----
    inline static const sf::Color BG{ 2, 3, 5 }, PANEL{ 6, 8, 12 }, CELL{ 11, 16, 23 };
    inline static const sf::Color LINE_MID{ 20, 96, 110 }, LINE_LOW{ 12, 70, 84 }, GRID{ 10, 18, 24 };
    inline static const sf::Color LABEL{ 170, 180, 196 }, DIM{ 138, 148, 166 }, DEAD{ 84, 92, 104 };
    inline static const sf::Color STOCK{ 59, 71, 89 }, CONS{ 20, 150, 159 }, CONS_T{ 95, 214, 224 };
    inline static const sf::Color AMB_HOT{ 255, 165, 40 }, VIOL{ 180, 108, 255 }, BONE{ 230, 221, 200 };
    inline static const sf::Color GOOD{ 80, 240, 130 }, BAD{ 255, 90, 74 };
    inline static const sf::Color MAT{ 150, 118, 84 }, MAT_T{ 214, 182, 140 };   ///< materials (7.0)

    void beginClose() {
        if (m_closing) return;
        m_closing = true;
        m_closeT = 0.f;
        if (m_fabT > 0.f) { m_fabT = 0.0001f; tickCraft(1.f); }   // a fabrication never gets lost
        closePopups();
        m_dragging = false; m_press = {};
        if (m_em) m_em->sfxUi("term.page.close");
    }

    static sf::Keyboard::Key keyFromName(const std::string& n) {
        if (n.size() == 1 && n[0] >= 'A' && n[0] <= 'Z')
            return static_cast<sf::Keyboard::Key>(static_cast<int>(sf::Keyboard::Key::A) + (n[0] - 'A'));
        if (n == "Tab") return sf::Keyboard::Key::Tab;
        return sf::Keyboard::Key::I;
    }

    ship::HullClass hullClass() const {
        if (m_em) {
            const size_t pi = m_em->getEntityIndex(m_playerEntityId);
            if (pi != (size_t)-1 && pi < m_em->players.size() && m_em->players[pi].kit.valid) return m_em->players[pi].kit.hullClass;
        }
        return m_design ? m_design->hullClass() : ship::HullClass::Medium;
    }

    // ========================================================================
    // SCREEN LAYOUT
    // ========================================================================

    struct R { float x = 0, y = 0, w = 0, h = 0;
        bool has(sf::Vector2f p) const { return p.x >= x && p.x <= x + w && p.y >= y && p.y <= y + h; } };

    // The five slots that hang off the ship (rigs have their own bar).
    enum Hang { H_HEAVY, H_PRIMARY, H_CORE, H_PLATING, H_DEFLECTOR, H_COUNT };
    struct HangSlot { R box; std::vector<sf::Vector2f> anchors; sf::Color color; const char* label; int fit; };
    std::array<HangSlot, H_COUNT> m_hang;

    static constexpr float CX = 800.f, CY = 430.f;
    float m_shipScale = 5.2f;
    sf::Transform m_shipXf;

    /// Two rows; Cargo Rack rigs (6.7) add columns, and the cells narrow to fit.
    R cargoRect(int i) const {
        const int n = m_inv ? static_cast<int>(m_inv->cargo.size()) : 18;
        const int cols = std::max(9, (n + 1) / 2);
        const float pitch = 630.f / cols;
        const float s = std::min(64.f, pitch - 6.f);
        return { CARGO_X + (i % cols) * pitch, 870.f + (i / cols) * 70.f, s, s };
    }
    static R beltRect(int i) { return { BELT_X + i * 64.f, 890.f, 58.f, 58.f }; }
    static R rigRect(int r) { return { 1370.f, 218.f + r * 92.f, 296.f, 80.f }; }
    static R rigIcon(int r) { const R b = rigRect(r); return { b.x, b.y + 2.f, 76.f, 76.f }; }
    R abRect(int l) const { const R& b = m_hang[H_PRIMARY].box; return { b.x + b.w - 36.f, b.y + 12.f + l * 30.f, 26.f, 24.f }; }
    /// 7.0: the left panel's left edge. Closed, it sits under the window
    /// (x 0..PW); open, it is out beside it (x -PW..0).
    float leftX() const { return -PW * m_leftT; }
    /// The right panel's left edge: CW-PW closed (under the window), CW open.
    float rightX() const { return CW - PW + PW * m_rightT; }
    /// Icon tabs on the window's left edge, riding the panel's outer edge:
    /// 0 STATS, 1 CRAFT, 2 ARMORY (dev).
    R leftTab(int page) const { return { leftX() - TABW, 150.f + page * 84.f, TABW - 6.f, 76.f }; }
    R rightTab() const { return { rightX() + PW + 6.f, 150.f, TABW - 6.f, 76.f }; }

    /// Seat the five hanging slots round the ship: each anchored to the part
    /// it fits, then nudged apart. A new arrangement every opening.
    void seatSlots() {
        std::mt19937 rng(m_seed * 2654435761u + 17u);
        std::uniform_real_distribution<float> U(-1.f, 1.f);
        std::uniform_real_distribution<float> U01(0.f, 1.f);

        // Ship geometry: scale to fit, nose up.
        std::vector<sf::Vector2f> outline = m_design ? m_design->renderOutline() : std::vector<sf::Vector2f>{};
        float rad = 30.f;
        for (const auto& p : outline) rad = std::max(rad, std::sqrt(p.x * p.x + p.y * p.y));
        m_shipScale = std::clamp(205.f / rad, 2.f, 7.f);
        m_shipXf = tdraw::hullXf({ CX, CY }, -tdraw::PI * 0.5f, m_shipScale);
        m_mesh = m_design ? tdraw::meshFromDesign(*m_design, 2.2f / m_shipScale * 1.6f) : tdraw::HullMesh{};

        const ship::KitProfile* kit = nullptr;
        if (m_em) {
            const size_t pi = m_em->getEntityIndex(m_playerEntityId);
            if (pi != (size_t)-1 && pi < m_em->players.size() && m_em->players[pi].kit.valid) kit = &m_em->players[pi].kit;
        }
        ship::KitProfile local;
        if (!kit && m_design) { local = m_design->kit(150.f); if (local.valid) kit = &local; }
        const auto W = [&](sf::Vector2f p) { return p; };   // anchors stay in ship space: the ship sways

        // anchors
        std::vector<sf::Vector2f> heavyA, primA, coreA, platA, deflA;
        sf::Vector2f nose{ 0.f, -rad };
        for (const auto& p : outline) if (p.y < nose.y) nose = p;
        if (kit && kit->gunCount > 0) heavyA.push_back(W(kit->gunPosPx[kit->spinalSlot]));
        else heavyA.push_back(W(nose));
        if (kit) for (int i = 0; i < kit->primaryCount; ++i) primA.push_back(W(kit->gunPosPx[kit->primarySlots[i]]));
        if (primA.empty()) primA.push_back(W(nose));
        if (kit) for (int e = 0; e < kit->engineCount; ++e) coreA.push_back(W(kit->enginePosPx[e]));
        if (coreA.empty()) coreA.push_back(W({ 0.f, rad * 0.6f }));
        const bool platRight = U01(rng) < 0.35f;
        sf::Vector2f flank{ platRight ? rad * 0.6f : -rad * 0.6f, 0.f };
        for (const auto& p : outline) if (platRight ? p.x > flank.x : p.x < flank.x) flank = p;
        platA.push_back(W(flank));
        const sf::Vector2f cen = m_design ? m_design->stats().hullCentroid : sf::Vector2f{ 0.f, 0.f };
        deflA.push_back(W(cen));

        // angles (screen degrees, 0 = right, 90 = down)
        const bool primLeft = U01(rng) < 0.5f;
        float ang[H_COUNT] = {
            -90.f + U(rng) * 22.f,
            (primLeft ? 152.f : 28.f) + U(rng) * 20.f,
            90.f + U(rng) * 22.f,
            (platRight ? 0.f : 180.f) + U(rng) * 18.f,
            (U01(rng) < 0.5f ? -148.f : -32.f) + U(rng) * 16.f };
        const auto norm = [](float a) { a = std::fmod(a, 360.f); return a < 0.f ? a + 360.f : a; };
        for (float& a : ang) a = norm(a);
        int order[H_COUNT] = { 0, 1, 2, 3, 4 };
        for (int it = 0; it < 40; ++it) {
            std::sort(order, order + H_COUNT, [&](int a, int b) { return ang[a] < ang[b]; });
            for (int i = 0; i < H_COUNT; ++i) {
                const int a = order[i], b = order[(i + 1) % H_COUNT];
                const float gap = norm(ang[b] - ang[a]);
                if (gap < 58.f) { const float push = (58.f - gap) * 0.5f; ang[a] = norm(ang[a] - push); ang[b] = norm(ang[b] + push); }
            }
        }
        const float RX = 400.f, RY = 268.f, BW = 240.f, BH = 80.f;
        const sf::Color cols[H_COUNT] = { VIOL, ui::CYAN, AMB_HOT, ui::TEXT, ui::CYAN };
        static const char* labels[H_COUNT] = { "HEAVY // RMB", "PRIMARY // LMB", "CORE", "PLATING", "DEFLECTOR" };
        const int fits[H_COUNT] = { inv::FIT_HEAVY, inv::FIT_PRIMARY_A, inv::FIT_CORE, inv::FIT_PLATING, inv::FIT_DEFLECTOR };
        std::vector<sf::Vector2f>* anchors[H_COUNT] = { &heavyA, &primA, &coreA, &platA, &deflA };
        for (int h = 0; h < H_COUNT; ++h) {
            const float r = ang[h] * tdraw::PI / 180.f;
            float bx = CX + RX * std::cos(r), by = CY + RY * std::sin(r);
            bx = std::clamp(bx, 300.f + BW * 0.5f, 1350.f - BW * 0.5f);
            by = std::clamp(by, 150.f + BH * 0.5f, 712.f - BH * 0.5f);
            m_hang[h] = { { std::round(bx - BW * 0.5f), std::round(by - BH * 0.5f), BW, BH }, *anchors[h], cols[h], labels[h], fits[h] };
        }
    }

    // ========================================================================
    // SCREEN INPUT
    // ========================================================================

    /// What is under the mouse.
    inv::Loc hit(sf::Vector2f m) const {
        for (int i = 0; i < static_cast<int>(m_inv->cargo.size()); ++i) if (cargoRect(i).has(m)) return { inv::Loc::Cargo, i };
        for (int i = 0; i < static_cast<int>(m_inv->belt.size()); ++i) if (beltRect(i).has(m)) return { inv::Loc::Belt, i };
        for (int r = 0; r < 4; ++r) if (rigRect(r).has(m)) return { inv::Loc::Fitted, inv::FIT_RIG0 + r };
        for (int h = 0; h < H_COUNT; ++h) if (m_hang[h].box.has(m)) {
            const int f = (h == H_PRIMARY) ? m_inv->primarySlot() : m_hang[h].fit;
            return { inv::Loc::Fitted, f };
        }
        return {};
    }

    void say(const std::string& s, bool bad) { m_msg = s; m_msgBad = bad; m_msgT = 2.6f; }

    bool touchesFit(const inv::Loc& a, const inv::Loc& b) const { return a.kind == inv::Loc::Fitted || b.kind == inv::Loc::Fitted; }

    /// One move, with every refusal explained.
    bool tryMove(const inv::Loc& from, const inv::Loc& to, bool quietIfWrong = false) {
        if (touchesFit(from, to) && m_locked) { say("FITTING LOCKED - IN COMBAT. SORT THE HOLD AND BELT ONLY", true); sfx("term.sealed"); return false; }
        const inv::Item* a = m_inv->at(from);
        const inv::Item* b = m_inv->at(to);
        if (!a || !b || a->empty()) return false;
        const inv::ItemDef* da = m_inv->def(*a);
        if (!m_inv->accepts(to, *a)) {
            if (quietIfWrong) return false;
            std::string why = "DOESN'T GO THERE";
            if (to.kind == inv::Loc::Belt) why = "THE BELT TAKES CONSUMABLES ONLY";
            else if (to.kind == inv::Loc::Fitted) why = std::string(inv::slotName(inv::fitSlotType(to.idx))) + " SLOT TAKES " + inv::slotName(inv::fitSlotType(to.idx)) + " GEAR ONLY";
            say(why, true); sfx("term.sealed");
            return false;
        }
        if (!b->empty() && !m_inv->accepts(from, *b) && b->def != a->def) {
            if (quietIfWrong) return false;
            say("CAN'T SWAP: " + m_inv->def(*b)->name + " DOESN'T FIT THERE", true); sfx("term.sealed");
            return false;
        }
        const float before = m_inv->load();
        if (!m_inv->move(from, to)) { if (!quietIfWrong) { say("STACK IS FULL", true); sfx("term.sealed"); } return false; }
        const float after = m_inv->load();
        m_sel = {};
        if (to.kind == inv::Loc::Fitted) sfx("term.refit.mount");
        else sfx("term.select");

        // Crossing a load mark: say what it does, every time.
        const float cap = capacityNow();
        const inv::LoadBand b0 = inv::Inventory::bandFor(*m_lua, before, cap), b1 = inv::Inventory::bandFor(*m_lua, after, cap);
        if (b1 != b0) {
            if (b1 == inv::LoadBand::Overloaded) say("OVERLOADED: HALF THRUST, NO DODGE", true);
            else if (b1 == inv::LoadBand::Heavy) say(std::string("HEAVY LOAD: ") + dodgeTierText(1), true);
            else say("LOAD FREE: THE FRAME'S OWN DODGE", false);
        }
        else if (to.kind == inv::Loc::Fitted && da) say("FITTED " + da->name, false);
        else if (from.kind == inv::Loc::Fitted && da) say("TOOK OFF " + da->name, false);
        return true;
    }

    /// Capacity with the Load Frame rigs (load bands are live, so this is too).
    float capacityNow() const { return capacityBase() * (1.f + m_inv->totals()[inv::S_LOAD_CAP] / 100.f); }

    std::string dodgeTierText(int band) const {
        const ship::HullClass c = hullClass();
        if (band >= 2) return "NO DODGE";
        if (band == 1) {
            if (c == ship::HullClass::Light) return "YOUR DODGE ROLLS LIKE A MEDIUM HULL";
            if (c == ship::HullClass::Medium) return "YOUR DODGE ROLLS LIKE A HEAVY HULL";
            return "AN EVEN SLOWER ROLL";
        }
        return "THE FRAME'S OWN DODGE";
    }

    void sfx(const char* k) { if (m_em) m_em->sfxUi(k); }

    // ========================================================================
    // SCREEN DRAWING
    // ========================================================================

    sf::RenderTarget& T() { return *m_window; }

    void outline(sf::RenderTarget& t, float x, float y, float w, float h, sf::Color c, float th) {
        ui::fill(t, x, y, w, th, c); ui::fill(t, x, y + h - th, w, th, c);
        ui::fill(t, x, y, th, h, c); ui::fill(t, x + w - th, y, th, h, c);
    }
    void box(const R& r, sf::Color fill, sf::Color edge, float th = 1.f) {
        ui::fill(T(), r.x, r.y, r.w, r.h, fill);
        outline(T(), r.x, r.y, r.w, r.h, edge, th);
    }
    void bar(sf::Vector2f a, sf::Vector2f b, float w, sf::Color c) {
        tdraw::Batch bt; bt.line(a, b, w, c); bt.draw(T());
    }
    sf::Color fade(sf::Color c) const { c.a = static_cast<std::uint8_t>(c.a * m_fadeK); return c; }
    void txt(const std::string& s, float x, float y, unsigned size, sf::Color c, float sp = 1.4f) { m_ui.text({ x, y }, s, size, fade(c), true, sp); }
    void txtR(const std::string& s, float right, float y, unsigned size, sf::Color c, float sp = 1.4f) { m_ui.textRight(right, y, s, size, fade(c), true, sp); }
    float tw(const std::string& s, unsigned size, float sp = 1.4f) const { return m_ui.textWidth(s, size, true, sp); }

    /// Fit `s` into `maxW`: smaller first, then cut.
    void txtFit(std::string s, float x, float y, unsigned size, sf::Color c, float maxW, unsigned minSize = 11) {
        unsigned sz = size;
        while (sz > minSize && tw(s, sz) > maxW) --sz;
        if (tw(s, sz) > maxW) {
            while (s.size() > 3 && tw(s + "..", sz) > maxW) s.pop_back();
            s += "..";
        }
        txt(s, x, y, sz, c);
    }

    /// The stock default shown in an empty slot (not a real item).
    static bool stockView(const inv::Item& it, const inv::ItemDef* d) { return d && (it.empty() || it.tier == 255); }

    sf::Color tierColor(const inv::Item& it, const inv::ItemDef* d) const {
        if (!d) return sf::Color(24, 34, 44);
        if (stockView(it, d)) return STOCK;
        if (d->slot == inv::Slot::Consumable) return CONS;
        if (d->slot == inv::Slot::Material) return MAT;
        return m_inv->cat->rarity(it.tier).color;
    }
    sf::Color tierText(const inv::Item& it, const inv::ItemDef* d) const {
        if (!d) return DIM;
        if (stockView(it, d)) return DIM;
        if (d->slot == inv::Slot::Consumable) return CONS_T;
        if (d->slot == inv::Slot::Material) return MAT_T;
        return m_inv->cat->rarity(it.tier).text;
    }
    std::string tierName(const inv::Item& it, const inv::ItemDef* d) const {
        if (!d) return "-";
        if (stockView(it, d)) return "STOCK";
        if (d->slot == inv::Slot::Consumable) return "CONSUMABLE";
        if (d->slot == inv::Slot::Material) return "MATERIAL";
        const inv::Rarity& r = m_inv->cat->rarity(it.tier);
        return (d->rakshari() && !r.rakshari.empty()) ? r.rakshari : r.name;
    }

    /// An item's square: tier border (or the Rakshari saw frame) and its icon.
    void itemSquare(const R& r, const inv::Item& it, const inv::ItemDef* d, float iconK, bool ghost = false) {
        sf::RenderTarget& t = T();
        ui::fill(t, r.x, r.y, r.w, r.h, CELL);
        if (d && d->rakshari() && !ghost) inv::Icons::get().frame(t, it.tier >= 4, r.x, r.y, r.w);
        else outline(t, r.x, r.y, r.w, r.h, ghost ? STOCK : tierColor(it, d), 2.f);
        if (d) {
            const float s = r.w * iconK;
            inv::Icons::get().draw(t, d->icon, r.x + (r.w - s) * 0.5f, r.y + (r.h - s) * 0.5f, s, ghost ? 150 : 255);
        }
    }

    // ---- TOP BAR ----
    void drawTopBar() {
        sf::RenderTarget& t = T();
        ui::fill(t, 0.f, 0.f, CW, 72.f, PANEL);
        ui::fill(t, 0.f, 71.f, CW, 1.f, LINE_MID);
        const std::string name = (m_shipName && !m_shipName->empty()) ? *m_shipName : "UNNAMED";
        txt("HUNTER-NET // MANIFEST", 48.f, 12.f, 11, DIM);
        txtFit(name, 48.f, 28.f, 28, ui::CYAN, 320.f);

        float x = 430.f;
        txt("SCRAP", x, 12.f, 11, DIM);
        {
            sf::RectangleShape q({ 14.f, 14.f }); q.setOrigin({ 7.f, 7.f }); q.setRotation(sf::degrees(-12.f));
            q.setPosition({ x + 7.f, 45.f }); q.setFillColor(ui::AMBER); t.draw(q);
        }
        txt(std::to_string(m_em ? m_em->scrap : 0), x + 24.f, 30.f, 24, ui::AMBER);

        x = 640.f;
        txt("THREAT // BOUNTY HEAT", x, 12.f, 11, DIM);
        const float trig = std::max(1.f, (*m_lua)["bounty"]["trigger"].get_or(25.f));
        const float heat = m_em ? m_em->bountyHeat : 0.f;
        const int lit = static_cast<int>(std::clamp(heat / trig, 0.f, 1.f) * 5.f + 0.001f);
        for (int i = 0; i < 5; ++i) {
            const R c{ x + i * 25.f, 36.f, 22.f, 12.f };
            if (i < lit) ui::fill(t, c.x, c.y, c.w, c.h, sf::Color(255, 122, 58));
            else box(c, sf::Color(42, 24, 16), sf::Color(90, 44, 26));
        }
        char b[64];
        std::snprintf(b, sizeof b, "HEAT %.0f / %.0f - RANK %.1f", heat, trig, rank());
        txt(b, x + 138.f, 33.f, 15, sf::Color(255, 154, 98));

        x = 1010.f;
        txt("VOID", x, 12.f, 11, DIM);
        box({ x, 36.f, 110.f, 12.f }, sf::Color(26, 16, 38), sf::Color(74, 42, 120));
        txt("NO READING", x + 124.f, 33.f, 15, sf::Color(120, 100, 150));

        txtR("HOLD - RUN SUSPENDED", CW - 40.f, 14.f, 15, ui::AMBER);
        txtR("[I] CLOSE  [HOVER] DETAILS  [DRAG] MOVE  [RMB] ACTIONS", CW - 40.f, 42.f, 11, DIM);
    }

    float rank() const {
        if (!m_em || !m_lua) return 0.f;
        sol::optional<sol::table> r = (*m_lua)["bounty"]["rank"];
        const float perLevel = r ? (*r)["per_sector"].get_or(2.f) : 2.f;
        const float perScrap = r ? (*r)["per_scrap"].get_or(1.f / 500.f) : 1.f / 500.f;
        const float perKill = r ? (*r)["per_kill"].get_or(1.f / 40.f) : 1.f / 40.f;
        const int sectors = (m_level && m_level->active) ? m_level->level.index : 0;
        return sectors * perLevel + m_em->runScrap * perScrap + m_em->runKills * perKill;
    }

    std::string sectorLine() const {
        char b[32]; std::snprintf(b, sizeof b, "SECTOR %02d", m_sector + 1);
        std::string s = b;
        const zonearch::ZoneDef* z = m_zone ? m_zone->def() : nullptr;
        if (z) { std::string n = z->display; for (auto& ch : n) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch))); s += " - " + n; }
        return s;
    }

    void drawStatusStrip() {
        sf::RenderTarget& t = T();
        const std::string tag = m_locked ? "IN COMBAT // FITTING LOCKED" : "OUT OF COMBAT // FITTING OPEN";
        const float w = tw(tag, 12) + 20.f;
        ui::fill(t, 48.f, 92.f, w, 24.f, m_locked ? sf::Color(255, 60, 40) : GOOD);
        txt(tag, 58.f, 96.f, 12, ui::INK);
        txt(sectorLine(), 48.f + w + 16.f, 96.f, 12, DIM);

        txt("FRAME", 48.f, 132.f, 12, DIM);
        std::string frame = "STOCK FRAME", mounts;
        if (m_design) {
            frame = std::string(m_design->spec().name) + " // " + m_design->spec().pattern;
            const auto& st = m_design->stats();
            char b[96];
            std::snprintf(b, sizeof b, "%d MOUNT%s - SPINAL %s - %d DRIVE%s", st.gunCount, st.gunCount == 1 ? "" : "S",
                st.riftShared ? "SHARED" : "DEDICATED", st.engineCount, st.engineCount == 1 ? "" : "S");
            mounts = b;
        }
        txt(frame, 48.f, 152.f, 16, ui::TEXT);
        txt(mounts, 48.f, 176.f, 12, DIM);
    }

    // ---- THE SHIP ----
    void drawShip() {
        tdraw::Batch b;
        // rings
        std::vector<sf::Vector2f> ell;
        for (int i = 0; i < 96; ++i) {
            const float a = tdraw::TAU * i / 96.f;
            ell.push_back({ CX + 390.f * std::cos(a), CY + 268.f * std::sin(a) });
        }
        for (int i = 0; i < 96; i += 2) b.line(ell[i], ell[(i + 1) % 96], 1.f, sf::Color(14, 58, 68));
        b.ring({ CX, CY }, 250.f, 1.f, sf::Color(12, 44, 52), 72);
        b.line({ CX - 20.f, CY }, { CX + 20.f, CY }, 1.f, LINE_MID);
        b.line({ CX, CY - 20.f }, { CX, CY + 20.f }, 1.f, LINE_MID);
        if (m_mesh.valid()) {
            const sf::Color fill = m_livery ? m_livery->paint.hull : sf::Color(40, 100, 255);
            const sf::Color edge = m_livery ? m_livery->paint.outline : sf::Color::White;
            tdraw::drawHull(b, m_mesh, m_shipXf, fill, edge, m_livery, &m_vscratch);
        }
        // the hitbox, dashed
        if (m_design) {
            const auto& pts = m_design->points();
            for (size_t i = 0; i < pts.size(); ++i)
                b.dashed(m_shipXf.transformPoint(pts[i]), m_shipXf.transformPoint(pts[(i + 1) % pts.size()]), 1.5f,
                    sf::Color(40, 245, 255, 110), 5.f, 6.f);
        }
        b.draw(T());
    }

    void drawHanging() {
        sf::RenderTarget& t = T();
        const sf::Vector2f m = mouse();
        for (int h = 0; h < H_COUNT; ++h) {
            const HangSlot& s = m_hang[h];
            // leader lines from the box edge to each anchor: drawn out on
            // opening, then a data pulse runs down each one
            const float grow = rev(0.34f + h * 0.045f, 0.2f);
            if (grow <= 0.f) continue;
            const sf::Vector2f bc{ s.box.x + s.box.w * 0.5f, s.box.y + s.box.h * 0.5f };
            int n = 0;
            for (const auto& A0 : s.anchors) {
                const sf::Vector2f A = m_shipXf.transformPoint(A0);
                const sf::Vector2f d = A - bc;
                const float k = std::min(std::fabs(d.x) > 0.01f ? (s.box.w * 0.5f) / std::fabs(d.x) : 99.f,
                    std::fabs(d.y) > 0.01f ? (s.box.h * 0.5f) / std::fabs(d.y) : 99.f);
                const sf::Vector2f e = bc + d * std::min(k, 1.f);
                const sf::Vector2f tip = e + (A - e) * grow;
                bar(e, tip, 2.f, ui::alpha(s.color, 0.85f));
                if (grow >= 0.999f) {
                    ui::fill(t, A.x - 4.f, A.y - 4.f, 8.f, 8.f, s.color);
                    const float ph = std::fmod(m_time * 0.7f + h * 0.23f + n * 0.37f, 1.f);
                    const sf::Vector2f q = e + (A - e) * ph;
                    ui::fill(t, q.x - 2.f, q.y - 2.f, 4.f, 4.f, ui::alpha(sf::Color(255, 255, 255), 0.8f * std::sin(ph * 3.14159f)));
                }
                ++n;
            }
        }
        for (int h = 0; h < H_COUNT; ++h) {
            const HangSlot& s = m_hang[h];
            const int f = (h == H_PRIMARY) ? m_inv->primarySlot() : s.fit;
            const inv::Loc here{ inv::Loc::Fitted, f };
            const inv::Item& it = m_inv->fit[f];
            const int eff = m_inv->effectiveDef(f);
            const inv::ItemDef* d = m_inv->cat->get(eff);
            const bool ghost = it.empty();
            const bool sel = m_sel == here && !m_dragging, hot = s.box.has(m) && !anyPopup();
            box(s.box, PANEL, sel ? ui::AMBER : (hot ? ui::alpha(s.color, 1.f) : ui::alpha(s.color, 0.75f)), sel ? 2.f : 1.f);
            if (canDropHere(here)) outline(t, s.box.x - 3.f, s.box.y - 3.f, s.box.w + 6.f, s.box.h + 6.f, ui::alpha(ui::AMBER, 0.55f), 1.f);
            const bool lifted = m_dragging && m_press == here;
            if (lifted) box({ s.box.x + 12.f, s.box.y + 12.f, 56.f, 56.f }, CELL, sf::Color(24, 34, 44), 2.f);
            else itemSquare({ s.box.x + 12.f, s.box.y + 12.f, 56.f, 56.f }, it, d, 0.82f, ghost && d && d->stock);
            const float tx = s.box.x + 80.f, maxW = s.box.w - 92.f - (h == H_PRIMARY ? 34.f : 0.f);
            std::string lab = s.label;
            if (h == H_PRIMARY) lab = std::string("PRIMARY ") + (m_inv->activePrimary == 0 ? "A" : "B") + " // LMB";
            txt(lab, tx, s.box.y + 10.f, 11, s.color);
            if (d) {
                txtFit(d->name, tx, s.box.y + 28.f, 15, ui::TEXT, maxW);
                char lb[48]; std::snprintf(lb, sizeof lb, " - LOAD %g", d->load);
                txtFit(tierName(it, d) + lb, tx, s.box.y + 54.f, 11, tierText(it, d), maxW, 9);
            }
            else {
                txt("- EMPTY -", tx, s.box.y + 28.f, 15, DEAD);
                txt(h == H_DEFLECTOR ? "NO SHIELD FITTED" : "NOTHING FITTED", tx, s.box.y + 54.f, 11, DEAD);
            }
            if (h == H_PRIMARY) for (int l = 0; l < 2; ++l) {
                const R r = abRect(l);
                const bool on = m_inv->activePrimary == l;
                box(r, on ? ui::CYAN : PANEL, ui::CYAN);
                txt(l == 0 ? "A" : "B", r.x + 8.f, r.y + 3.f, 12, on ? ui::INK : ui::CYAN);
            }
            if (m_dragging && hit(m) == here && canDropHere(here)) outline(t, s.box.x - 4.f, s.box.y - 4.f, s.box.w + 8.f, s.box.h + 8.f, GOOD, 2.f);
            cover({ s.box.x - 4.f, s.box.y - 4.f, s.box.w + 8.f, s.box.h + 8.f }, rev(0.38f + h * 0.045f, 0.14f));
        }
    }

    bool canDropHere(const inv::Loc& l) const {
        if (!m_sel.valid() || m_sel == l) return false;
        const inv::Item* a = const_cast<inv::Inventory*>(m_inv)->at(m_sel);
        if (!a || a->empty()) return false;
        if ((l.kind == inv::Loc::Fitted || m_sel.kind == inv::Loc::Fitted) && m_locked) return false;
        return m_inv->accepts(l, *a);
    }

    void drawRigs() {
        const sf::Vector2f m = mouse();
        txt("RIGS - 4", 1370.f, 190.f, 12, DIM);
        for (int r = 0; r < 4; ++r) {
            const int f = inv::FIT_RIG0 + r;
            const inv::Loc here{ inv::Loc::Fitted, f };
            const inv::Item& it = m_inv->fit[f];
            const inv::ItemDef* d = m_inv->def(it);
            const R ic = rigIcon(r), row = rigRect(r);
            (void)m;
            if (m_dragging && m_press == here) box(ic, CELL, sf::Color(24, 34, 44), 2.f);
            else itemSquare(ic, it, d, 0.74f);
            ring(here, ic);
            (void)row;
            const float tx = ic.x + 88.f;
            if (d) {
                txtFit(d->name, tx, ic.y + 6.f, 14, ui::TEXT, 200.f);
                txtFit(tierName(it, d), tx, ic.y + 28.f, 11, tierText(it, d), 200.f);
                txtFit(d->line, tx, ic.y + 48.f, 11, GOOD, 200.f);
            }
            else {
                txt("EMPTY RIG", tx, ic.y + 6.f, 14, DEAD);
                txt("LOAD 1 EACH", tx, ic.y + 28.f, 11, DEAD);
            }
            cover({ row.x - 4.f, row.y - 4.f, row.w + 8.f, row.h + 8.f }, rev(0.40f + r * 0.05f, 0.14f));
        }
    }

    // ---- LOAD BAR ----
    void drawLoad() {
        sf::RenderTarget& t = T();
        const float X = 440.f, Y = 744.f, W = 820.f, SC = 1.25f;
        const float cap = capacityNow(), load = m_inv->load();
        const auto px = [&](float l) { return std::min(W - 2.f, l / cap / SC * W); };
        const inv::LoadBand band = inv::Inventory::bandFor(*m_lua, load, cap);
        const sf::Color c = band == inv::LoadBand::Overloaded ? sf::Color(255, 48, 0) : band == inv::LoadBand::Heavy ? ui::AMBER : ui::CYAN;
        txt("EQUIP LOAD", X, Y, 12, DIM);
        char b[96];
        std::snprintf(b, sizeof b, "%g / %g - %d%% - %s", load, cap, static_cast<int>(std::round(load / cap * 100.f)),
            band == inv::LoadBand::Overloaded ? "OVERLOADED" : band == inv::LoadBand::Heavy ? "HEAVY" : "FREE");
        txtR(b, X + W, Y - 2.f, 15, c);
        const float by = Y + 22.f;
        box({ X, by, W, 16.f }, CELL, LINE_MID);
        ui::fill(t, X + 1.f, by + 1.f, px(m_loadShown), 14.f, c);

        // projection of the pick
        float proj = -1.f;
        std::string what;
        if (m_sel.valid()) {
            const inv::Item* a = m_inv->at(m_sel);
            const inv::ItemDef* d = a ? m_inv->def(*a) : nullptr;
            if (d && d->slot != inv::Slot::Consumable) {
                if (m_sel.kind == inv::Loc::Fitted) proj = load - d->load;
                else {
                    const inv::Loc to = m_inv->quickFitTarget(m_sel);
                    const inv::Item* cur = m_inv->at(to);
                    const inv::ItemDef* cd = cur ? m_inv->def(*cur) : nullptr;
                    proj = load - (cd ? cd->load : 0.f) + d->load;
                }
                what = d->name;
            }
        }
        if (proj >= 0.f && std::fabs(proj - load) > 0.01f) {
            const float a = std::min(px(load), px(proj)), e = std::max(px(load), px(proj));
            const inv::LoadBand nb = inv::Inventory::bandFor(*m_lua, proj, cap);
            const sf::Color pc = proj > load ? (nb != band ? ui::AMBER : sf::Color(159, 180, 200)) : GOOD;
            for (float s = a; s < e; s += 8.f) ui::fill(t, X + 1.f + s, by + 1.f, std::min(4.f, e - s), 14.f, pc);
            char pb[160];
            const bool fitting = m_sel.kind != inv::Loc::Fitted;
            std::snprintf(pb, sizeof pb, "%s %s -> %g / %g (%d%%) - %s", fitting ? "FITTING" : "TAKING OFF", what.c_str(), proj, cap,
                static_cast<int>(std::round(proj / cap * 100.f)),
                nb == inv::LoadBand::Overloaded ? "OVERLOADED: HALF THRUST, NO DODGE"
                : nb == inv::LoadBand::Heavy ? ("HEAVY: " + dodgeTierText(1)).c_str() : "FREE");
            txt(pb, X, by + 44.f, 12, nb != band && proj > load ? ui::AMBER : DIM);
        }
        const float m70 = X + 0.7f / SC * W, m100 = X + 1.f / SC * W;
        ui::fill(t, m70, by - 6.f, 2.f, 28.f, ui::AMBER);
        ui::fill(t, m100, by - 6.f, 2.f, 28.f, sf::Color(255, 48, 0));
        txt("FREE", X, by + 22.f, 11, ui::CYAN);
        txt("70% HEAVY", m70 + 7.f, by + 22.f, 11, ui::AMBER);
        txt("100% OVERLOADED", m100 + 7.f, by + 22.f, 11, sf::Color(255, 90, 42));

        // the last thing the screen had to say
        if (m_msgT > 0.f && !m_msg.empty()) {
            const float a = std::clamp(m_msgT / 0.5f, 0.f, 1.f);
            txt(m_msg, X, by + 64.f, 13, ui::alpha(m_msgBad ? sf::Color(255, 150, 90) : GOOD, a));
        }
    }

    // ---- CARGO / BELT ----
    void drawCargo() {
        const sf::Vector2f m = mouse();
        int used = 0;
        for (const auto& c : m_inv->cargo) if (!c.empty()) ++used;
        txt("CARGO HOLD", CARGO_X, 846.f, 13, ui::TEXT);
        txt(std::to_string(used) + " / " + std::to_string(m_inv->cargo.size()) + " - NOT COUNTED IN LOAD", CARGO_X + 140.f, 848.f, 11, DIM);
        for (int i = 0; i < static_cast<int>(m_inv->cargo.size()); ++i) {
            const R r = cargoRect(i);
            const inv::Loc here{ inv::Loc::Cargo, i };
            const inv::Item& it = m_inv->cargo[i];
            const inv::ItemDef* d = m_inv->def(it);
            const bool lifted = m_dragging && m_press == here;
            if (d && !lifted) itemSquare(r, it, d, 0.72f);
            else box(r, CELL, r.has(m) ? LINE_MID : sf::Color(24, 34, 44), 2.f);
            if (lifted) d = nullptr;
            if (d && it.count > 1) txtR("x" + std::to_string(it.count), r.x + r.w - 4.f, r.y + r.h - 17.f, 11, ui::AMBER);
            ring(here, r);
        }
    }

    void drawBelt() {
        const sf::Vector2f m = mouse();
        txt("BELT", BELT_X, 866.f, 13, ui::TEXT);
        txt("CONSUMABLES - KEYS 1-8", BELT_X + 72.f, 868.f, 11, DIM);
        for (int i = 0; i < static_cast<int>(m_inv->belt.size()); ++i) {
            const R r = beltRect(i);
            const inv::Loc here{ inv::Loc::Belt, i };
            const inv::Item& it = m_inv->belt[i];
            const inv::ItemDef* d = m_inv->def(it);
            box(r, CELL, d ? CONS : (r.has(m) ? LINE_MID : sf::Color(24, 34, 44)));
            if (d && m_dragging && m_press == here) d = nullptr;   // lifted
            if (d) inv::Icons::get().draw(T(), d->icon, r.x + 9.f, r.y + 9.f, 40.f);
            txt(std::to_string(i + 1), r.x + 4.f, r.y + 2.f, 11, d ? ui::AMBER : DEAD);
            if (d && it.count > 1) txtR("x" + std::to_string(it.count), r.x + r.w - 3.f, r.y + r.h - 17.f, 11, ui::AMBER);
            ring(here, r);
        }
    }

    // ---- SIDE PANELS AND THEIR ICON TABS (7.0: outside the window) ----
    enum TabIcon { TI_STATS, TI_CRAFT, TI_ARMORY, TI_RECORD };

    /// An icon tab: a small square plate with a drawn icon and its name under.
    void tab(const R& r, TabIcon ic, const char* label, sf::Color c, bool on) {
        const bool hot = r.has(mouse()) && !anyPopup();
        ui::fill(T(), r.x + 4.f, r.y + 5.f, r.w, r.h, sf::Color(0, 0, 0, 110));
        box(r, on ? ui::alpha(c, 0.22f) : (hot ? sf::Color(14, 22, 30) : PANEL), on || hot ? c : ui::alpha(c, 0.6f), on ? 2.f : 1.f);
        const sf::Vector2f o{ r.x + r.w * 0.5f, r.y + 28.f };
        tdraw::Batch b;
        switch (ic) {
        case TI_STATS:     // three bars of different length
            for (int i = 0; i < 3; ++i) {
                const float w = (i == 0 ? 26.f : i == 1 ? 16.f : 21.f);
                b.line({ o.x - 13.f, o.y - 9.f + i * 9.f }, { o.x - 13.f + w, o.y - 9.f + i * 9.f }, 4.f, c);
            }
            break;
        case TI_CRAFT: {   // a gear
            b.ring(o, 9.f, 3.f, c, 20);
            for (int i = 0; i < 8; ++i) {
                const float a = tdraw::TAU * i / 8.f;
                b.line({ o.x + std::cos(a) * 10.f, o.y + std::sin(a) * 10.f }, { o.x + std::cos(a) * 15.f, o.y + std::sin(a) * 15.f }, 4.f, c);
            }
            break;
        }
        case TI_ARMORY:    // a crate
            b.line({ o.x - 14.f, o.y - 10.f }, { o.x + 14.f, o.y - 10.f }, 2.f, c);
            b.line({ o.x - 14.f, o.y + 12.f }, { o.x + 14.f, o.y + 12.f }, 2.f, c);
            b.line({ o.x - 14.f, o.y - 10.f }, { o.x - 14.f, o.y + 12.f }, 2.f, c);
            b.line({ o.x + 14.f, o.y - 10.f }, { o.x + 14.f, o.y + 12.f }, 2.f, c);
            b.line({ o.x - 14.f, o.y - 10.f }, { o.x + 14.f, o.y + 12.f }, 2.f, c);
            b.line({ o.x + 14.f, o.y - 10.f }, { o.x - 14.f, o.y + 12.f }, 2.f, c);
            break;
        case TI_RECORD:    // a log: lines with tally marks
            b.line({ o.x - 12.f, o.y - 13.f }, { o.x + 12.f, o.y - 13.f }, 2.f, c);
            b.line({ o.x - 12.f, o.y + 13.f }, { o.x + 12.f, o.y + 13.f }, 2.f, c);
            b.line({ o.x - 12.f, o.y - 13.f }, { o.x - 12.f, o.y + 13.f }, 2.f, c);
            b.line({ o.x + 12.f, o.y - 13.f }, { o.x + 12.f, o.y + 13.f }, 2.f, c);
            for (int i = 0; i < 4; ++i) b.line({ o.x - 7.f + i * 4.5f, o.y - 6.f }, { o.x - 7.f + i * 4.5f, o.y + 6.f }, 2.f, c);
            b.line({ o.x - 9.f, o.y + 5.f }, { o.x + 9.f, o.y - 5.f }, 2.f, c);
            break;
        }
        b.draw(T());
        const float w = tw(label, 9, 1.f);
        txt(label, r.x + (r.w - w) * 0.5f, r.y + r.h - 18.f, 9, on || hot ? c : ui::alpha(c, 0.8f), 1.f);
    }

    /// Both panels and their tabs. Drawn BEFORE the window's ground, so a
    /// closed panel hides under the window and slides out from its edge.
    void drawPanels() {
        if (m_leftPage == 2 && !armoryOn()) { m_leftPage = 0; m_leftOpen = false; }
        if (m_leftT > 0.01f) {
            const float x = leftX();
            ui::fill(T(), x, 0.f, PW, CH, PANEL);
            ui::fill(T(), x, 0.f, 1.f, CH, LINE_MID);
            ui::fill(T(), x, 0.f, PW, 2.f, ui::alpha(m_leftPage == 1 ? ui::AMBER : m_leftPage == 2 ? sf::Color(255, 120, 90) : ui::CYAN, 0.8f));
            if (m_leftPage == 0) drawStats(x + 22.f, 90.f, 388.f);
            else if (m_leftPage == 1) drawCraft(x + 22.f, 90.f, 388.f);
            else drawArmory(x + 22.f, 90.f, 388.f);
        }
        if (m_rightT > 0.01f) {
            const float x = rightX();
            ui::fill(T(), x, 0.f, PW, CH, PANEL);
            ui::fill(T(), x + PW - 1.f, 0.f, 1.f, CH, LINE_MID);
            ui::fill(T(), x, 0.f, PW, 2.f, ui::alpha(ui::AMBER, 0.8f));
            drawRecord(x + 22.f, 90.f, 388.f);
        }
        const bool s = m_leftOpen && m_leftPage == 0, c = m_leftOpen && m_leftPage == 1, a = m_leftOpen && m_leftPage == 2;
        tab(leftTab(0), TI_STATS, "STATS", ui::CYAN, s);
        tab(leftTab(1), TI_CRAFT, "CRAFT", ui::AMBER, c);
        if (armoryOn()) tab(leftTab(2), TI_ARMORY, "ARMORY", sf::Color(255, 120, 90), a);
        tab(rightTab(), TI_RECORD, "RECORD", ui::AMBER, m_rightOpen);
    }

    // ========================================================================
    // THE ARMORY (dev, 6.6): every catalogue item at any rarity
    // ========================================================================
    // Shown only while DevState::armory is on (dev menu, PLAYER tab). LMB puts
    // a fresh roll of the item into the hold; RMB puts it in and fits it at
    // once (consumables go to the belt). It ignores the combat lock: it is a
    // test bench, not part of the game.
    static constexpr int ARM_COLS = 8;
    static constexpr float ARM_CELL = 48.f;

    bool armoryOn() const { return m_devState && m_devState->armory; }

    /// Every item, grouped by slot, alphabetical inside a slot.
    std::vector<int> armoryItems() const {
        std::vector<int> v;
        if (!m_inv || !m_inv->cat) return v;
        for (int id = 0;; ++id) {
            const inv::ItemDef* d = m_inv->cat->get(id);
            if (!d) break;
            v.push_back(id);
        }
        std::stable_sort(v.begin(), v.end(), [&](int a, int b) {
            const inv::ItemDef* da = m_inv->cat->get(a);
            const inv::ItemDef* db = m_inv->cat->get(b);
            if (da->slot != db->slot) return static_cast<int>(da->slot) < static_cast<int>(db->slot);
            return da->name < db->name;
        });
        return v;
    }
    R armTierBtn(int t) const { return { leftX() + 16.f + t * 80.f, 150.f, 74.f, 28.f }; }
    R armCell(int i) const {
        return { leftX() + 22.f + (i % ARM_COLS) * ARM_CELL, 196.f + (i / ARM_COLS) * ARM_CELL, ARM_CELL - 4.f, ARM_CELL - 4.f };
    }
    R armBtn(int k) const { return { leftX() + 14.f + k * 134.f, 72.f + PANEL_H - 50.f, 126.f, 32.f }; }
    R rangeBtn() const { return { leftX() + 18.f, 72.f + PANEL_H - 90.f, 394.f, 32.f }; }

    /// The tier this item will actually come in (its own range wins).
    int armTierFor(const inv::ItemDef* d) const { return std::clamp(m_armTier, d->minTier, d->maxTier); }

    void armoryGive(int id, bool fitNow) {
        const inv::ItemDef* d = m_inv->cat->get(id);
        if (!d) return;
        const int tier = armTierFor(d);
        const int count = d->slot == inv::Slot::Consumable ? std::max(1, d->maxStack) : 1;
        if (!m_inv->add(m_inv->cat->make(id, tier, m_inv->rng, count))) {
            say("THE HOLD IS FULL - CLEAR IT FIRST", true);
            sfx("term.sealed");
            return;
        }
        std::string what = d->name + " (" + tierName(inv::Item{ id, static_cast<std::uint8_t>(tier), 1 }, d) + ")";
        if (fitNow && d->slot != inv::Slot::Consumable) {
            // The newest copy in the hold: the last cargo slot holding this def.
            for (int i = static_cast<int>(m_inv->cargo.size()) - 1; i >= 0; --i) {
                const inv::Item& it = m_inv->cargo[i];
                if (it.empty() || it.def != id) continue;
                const inv::Loc from{ inv::Loc::Cargo, i };
                const inv::Loc to = m_inv->quickFitTarget(from);
                if (to.valid() && m_inv->move(from, to)) { say("FITTED " + what, false); sfx("term.refit.mount"); return; }
                break;
            }
            say("IN THE HOLD: " + what + " (NO SLOT TO FIT)", false);
        }
        else say("INTO THE " + std::string(d->slot == inv::Slot::Consumable ? "BELT / HOLD: " : "HOLD: ") + what, false);
        sfx("term.select");
    }

    void armoryInput(const sf::Vector2f& m, bool pressed, bool rPressed) {
        for (int t = 0; t < 5; ++t) if (pressed && armTierBtn(t).has(m)) { m_armTier = t; sfx("term.hover"); return; }
        const std::vector<int> items = armoryItems();
        for (int i = 0; i < static_cast<int>(items.size()); ++i)
            if ((pressed || rPressed) && armCell(i).has(m)) { armoryGive(items[i], rPressed); return; }
        if (pressed && armBtn(0).has(m)) {
            for (auto& it : m_inv->cargo) it = inv::Item{};
            say("HOLD CLEARED", false); sfx("term.select"); m_sel = {}; return;
        }
        if (pressed && armBtn(1).has(m) && m_em) { m_em->scrap += 1000; say("+1000 SCRAP", false); sfx("term.select"); return; }
        // Target dummies (6.8b). Needs flight, so the screen closes.
        if (pressed && rangeBtn().has(m)) { m_dummyReq = true; sfx("term.select"); beginClose(); return; }
        if (pressed && armBtn(2).has(m)) {
            int n = 0;
            for (int id : items) {
                const inv::ItemDef* d = m_inv->cat->get(id);
                if (d && d->slot == inv::Slot::Consumable && m_inv->add(m_inv->cat->make(id, 2, m_inv->rng, std::max(1, d->maxStack)))) ++n;
            }
            say(n ? "CONSUMABLES TOPPED UP" : "NO ROOM FOR CONSUMABLES", n == 0); sfx("term.select"); return;
        }
    }

    void drawArmory(float x, float y, float w) {
        txt("ARMORY // DEV", x, y, 20, sf::Color(255, 120, 90));
        txt("EVERY ITEM. LMB = INTO THE HOLD. RMB = FIT IT NOW.", x, y + 28.f, 10, DIM);
        txt("PICK A RARITY (AN ITEM'S OWN RANGE WINS):", x, y + 44.f, 10, DIM);
        const sf::Vector2f m = mouse();
        for (int t = 0; t < 5; ++t) {
            const R b = armTierBtn(t);
            const inv::Rarity& ra = m_inv->cat->rarity(t);
            const bool on = m_armTier == t;
            box(b, on ? ui::alpha(ra.color, 0.35f) : CELL, on ? ra.color : (b.has(m) ? LINE_MID : LINE_LOW), on ? 2.f : 1.f);
            txtFit(ra.name, b.x + 6.f, b.y + 8.f, 10, on ? ui::TEXT : LABEL, b.w - 10.f, 8);
        }
        const std::vector<int> items = armoryItems();
        int hover = -1;
        inv::Slot last = inv::Slot::None;
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const inv::ItemDef* d = m_inv->cat->get(items[i]);
            const R c = armCell(i);
            const int tier = armTierFor(d);
            const inv::Item ghost{ items[i], static_cast<std::uint8_t>(tier), 1 };
            const bool over = c.has(m);
            if (over) hover = i;
            box(c, over ? ui::alpha(tierColor(ghost, d), 0.25f) : CELL, d->slot != last ? ui::alpha(ui::CYAN, 0.6f) : LINE_LOW);
            last = d->slot;
            outline(T(), c.x, c.y + c.h - 3.f, c.w, 3.f, tierColor(ghost, d), 1.f);
            if (d->rakshari() && tier >= 3) inv::Icons::get().frame(T(), tier >= 4, c.x + 2.f, c.y + 2.f, c.w - 4.f);
            inv::Icons::get().draw(T(), d->icon, c.x + 5.f, c.y + 4.f, c.w - 10.f);
        }
        // Hovered: what you'd get.
        const float iy = 196.f + ((static_cast<int>(items.size()) + ARM_COLS - 1) / ARM_COLS) * ARM_CELL + 8.f;
        if (hover >= 0) {
            const inv::ItemDef* d = m_inv->cat->get(items[hover]);
            const int tier = armTierFor(d);
            const inv::Item ghost{ items[hover], static_cast<std::uint8_t>(tier), 1 };
            txtFit(d->name, x, iy, 14, ui::TEXT, w);
            txtFit(tierName(ghost, d) + " - " + inv::slotName(d->slot) + (d->stock ? " - STOCK" : "") + " - " + d->origin,
                x, iy + 20.f, 10, tierText(ghost, d), w);
            wrap(d->line, x, iy + 36.f, w, 10, LABEL, 2);
        }
        else txt("HOVER AN ITEM. CYAN EDGE = A NEW SLOT GROUP.", x, iy, 10, DEAD);
        {
            const R b = rangeBtn();
            box(b, b.has(m) ? ui::alpha(sf::Color(255, 120, 90), 0.2f) : CELL, b.has(m) ? sf::Color(255, 120, 90) : LINE_MID);
            txtFit("TARGET DUMMIES: SMALL / MEDIUM / LARGE, NO HUNT (AGAIN = CLEAR)", b.x + 8.f, b.y + 10.f, 10, ui::TEXT, b.w - 12.f, 8);
        }
        const char* labels[3] = { "CLEAR HOLD", "+1000 SCRAP", "FILL CONSUMABLES" };
        for (int k = 0; k < 3; ++k) {
            const R b = armBtn(k);
            box(b, b.has(m) ? ui::alpha(sf::Color(255, 120, 90), 0.2f) : CELL, b.has(m) ? sf::Color(255, 120, 90) : LINE_MID);
            txtFit(labels[k], b.x + 8.f, b.y + 10.f, 10, ui::TEXT, b.w - 12.f, 8);
        }
    }



    // ========================================================================
    // THE FABRICATOR (crafting consumables for scrap)
    // ========================================================================
    // Every item with `craft = <scrap>` in items.lua. One at a time: the scrap
    // is paid up front, the item comes out after inventory.craft_time, onto the
    // belt (its stack first) or into the hold. Locked in combat, like fitting:
    // otherwise a pause would be a free medkit factory mid-fight.

    std::vector<int> craftables() const {
        std::vector<int> v;
        if (!m_inv || !m_inv->cat) return v;
        for (int id = 0;; ++id) {
            const inv::ItemDef* d = m_inv->cat->get(id);
            if (!d) break;
            if (d->craftCost > 0) v.push_back(id);
        }
        return v;
    }
    R craftRow(int i) const { return { leftX() + 14.f, 200.f + i * 150.f, 402.f, 138.f }; }
    R craftBtn(int i) const { const R r = craftRow(i); return { r.x + r.w - 124.f, r.y + r.h - 44.f, 112.f, 34.f }; }

    /// Why this can't be made right now, or empty.
    std::string craftBlock(int defId) const {
        const inv::ItemDef* d = m_inv->cat->get(defId);
        if (!d) return "?";
        if (m_locked) return "IN COMBAT";
        if (m_fabT > 0.f) return "BUSY";
        if (!m_em || m_em->scrap < d->craftCost) return "NEED SCRAP";
        if (!m_inv->hasRoomFor(inv::Item{ defId, 2, 1 })) return "NO ROOM";
        return "";
    }

    void startCraft(int defId) {
        const std::string why = craftBlock(defId);
        const inv::ItemDef* d = m_inv->cat->get(defId);
        if (!d) return;
        if (!why.empty()) {
            say(why == "IN COMBAT" ? "FABRICATOR LOCKED - IN COMBAT" : why == "NEED SCRAP" ? "NOT ENOUGH SCRAP FOR " + d->name
                : why == "NO ROOM" ? "NO ROOM ON THE BELT OR IN THE HOLD" : "THE FABRICATOR IS BUSY", true);
            sfx("term.sealed");
            return;
        }
        m_em->scrap -= d->craftCost;
        m_fabDef = defId;
        m_fabTotal = std::max(0.1f, (*m_lua)["inventory"]["craft_time"].get_or(0.8f));
        m_fabT = m_fabTotal;
        sfx("term.refit.mount");
    }

    /// Called every frame: finishes a fabrication.
    void tickCraft(float dt) {
        if (m_fabT <= 0.f) return;
        m_fabT -= dt;
        if (m_fabT > 0.f) return;
        m_fabT = 0.f;
        const inv::ItemDef* d = m_inv->cat->get(m_fabDef);
        if (!d) return;
        if (m_inv->add(m_inv->cat->make(m_fabDef, 2, m_inv->rng))) { say("FABRICATED " + d->name, false); m_fabFlash = 0.6f; m_fabLast = m_fabDef; }
        else { m_em->scrap += d->craftCost; say("NO ROOM - SCRAP REFUNDED", true); }
        sfx("term.select");
    }

    void drawCraft(float x, float y, float w) {
        txt("FABRICATOR", x, y, 20, ui::AMBER);
        txt("SCRAP INTO CONSUMABLES. NOT IN COMBAT.", x, y + 28.f, 10, DIM);
        {
            sf::RectangleShape q({ 12.f, 12.f }); q.setOrigin({ 6.f, 6.f }); q.setRotation(sf::degrees(-12.f));
            q.setPosition({ x + 6.f, y + 64.f }); q.setFillColor(ui::AMBER); T().draw(q);
            txt(std::to_string(m_em ? m_em->scrap : 0) + " SCRAP", x + 22.f, y + 56.f, 16, ui::AMBER);
        }
        if (m_locked) txtR("LOCKED - IN COMBAT", x + w, y + 58.f, 11, sf::Color(255, 120, 90));
        const std::vector<int> cs = craftables();
        if (cs.empty()) { txt("NOTHING CRAFTABLE IN ITEMS.LUA", x, y + 120.f, 12, DEAD); return; }
        const sf::Vector2f m = mouse();
        for (int i = 0; i < static_cast<int>(cs.size()); ++i) {
            const inv::ItemDef* d = m_inv->cat->get(cs[i]);
            if (!d) continue;
            const R r = craftRow(i);
            const bool making = m_fabT > 0.f && m_fabDef == cs[i];
            const bool flash = m_fabFlash > 0.f && m_fabLast == cs[i];
            box(r, flash ? ui::alpha(GOOD, 0.12f) : CELL, making ? ui::AMBER : (flash ? GOOD : LINE_LOW));
            const R ic{ r.x + 12.f, r.y + 12.f, 64.f, 64.f };
            box(ic, PANEL, CONS);
            inv::Icons::get().draw(T(), d->icon, ic.x + 8.f, ic.y + 8.f, 48.f);
            txtFit(d->name, r.x + 90.f, r.y + 12.f, 14, ui::TEXT, r.w - 100.f);
            wrap(d->line, r.x + 90.f, r.y + 36.f, r.w - 100.f, 10, LABEL, 2);
            txt("CARRIED " + std::to_string(m_inv->countOf(cs[i])), r.x + 12.f, r.y + r.h - 34.f, 11, DIM);
            const bool afford = m_em && m_em->scrap >= d->craftCost;
            txt(std::to_string(d->craftCost) + " SCRAP", r.x + 12.f, r.y + r.h - 18.f, 12, afford ? ui::AMBER : BAD);
            const R b = craftBtn(i);
            const std::string why = craftBlock(cs[i]);
            if (making) {
                const float k = 1.f - m_fabT / std::max(0.01f, m_fabTotal);
                box(b, PANEL, ui::AMBER);
                ui::fill(T(), b.x + 2.f, b.y + 2.f, (b.w - 4.f) * k, b.h - 4.f, ui::alpha(ui::AMBER, 0.5f));
                txt("MAKING", b.x + 22.f, b.y + 10.f, 12, ui::TEXT);
            }
            else {
                const bool ok = why.empty(), hot = ok && b.has(m);
                box(b, hot ? ui::alpha(GOOD, 0.25f) : PANEL, ok ? GOOD : DEAD);
                const std::string label = ok ? "CRAFT" : why;
                txt(label, b.x + (b.w - tw(label, 12)) * 0.5f, b.y + 10.f, 12, ok ? GOOD : DEAD);
            }
        }
    }

    void drawRecord(float x, float y, float w) {
        txt("RUN RECORD", x, y, 20, ui::AMBER);
        txt("THIS CONTRACT", x, y + 30.f, 11, DIM);
        y += 64.f;
        auto row = [&](const std::string& k, const std::string& v, sf::Color vc = ui::TEXT) {
            txt(k, x, y, 13, LABEL); txtR(v, x + w, y, 13, vc); y += 24.f;
        };
        const auto hms = [](float s) {
            const int t = static_cast<int>(s), h = t / 3600, m = (t / 60) % 60, sec = t % 60;
            char b[16]; std::snprintf(b, sizeof b, "%02d:%02d:%02d", h, m, sec); return std::string(b);
        };
        row("ZONE", sectorLine());
        row("TIME IN RUN", hms(m_runTime), ui::CYAN);
        row("TIME IN SECTOR", hms(m_log ? m_log->sectorTime : 0.f));
        y += 12.f;
        const int total = m_log ? m_log->total : 0;
        txt("KILLS", x, y, 12, ui::AMBER); txtR(std::to_string(total), x + w, y, 12, ui::AMBER);
        ui::fill(T(), x, y + 18.f, w, 1.f, sf::Color(74, 58, 0));
        y += 28.f;
        if (m_log && !m_log->kills.empty()) {
            int most = 1;
            for (const auto& kv : m_log->kills) most = std::max(most, kv.second);
            std::vector<std::pair<std::string, int>> v(m_log->kills.begin(), m_log->kills.end());
            std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            for (size_t i = 0; i < v.size() && i < 10; ++i) {
                txtFit(v[i].first, x, y, 13, LABEL, 140.f);
                ui::fill(T(), x + 150.f, y + 5.f, 190.f, 8.f, CELL);
                const auto ci = m_log->killColor.find(v[i].first);
                ui::fill(T(), x + 150.f, y + 5.f, std::max(3.f, 190.f * v[i].second / most), 8.f, ci != m_log->killColor.end() ? ci->second : sf::Color(200, 70, 55));
                txtR(std::to_string(v[i].second), x + w, y, 13, ui::TEXT);
                y += 22.f;
            }
        }
        else { txt("NO KILLS YET", x, y, 13, DEAD); y += 22.f; }
        y += 14.f;
        row("OBJECTS DESTROYED", std::to_string(m_log ? m_log->objects : 0));
        row("ELITES KILLED", std::to_string(m_log ? m_log->elites : 0));
        row("MINI-BOSSES KILLED", std::to_string(m_log ? m_log->miniBosses : 0), (m_log && m_log->miniBosses) ? sf::Color(255, 122, 58) : DIM);
        row("BOSSES KILLED", std::to_string(m_log ? m_log->bosses : 0), (m_log && m_log->bosses) ? sf::Color(255, 48, 0) : DIM);
        y += 14.f;
        box({ x, y, w, 96.f }, PANEL, sf::Color(179, 32, 42));
        txt("STRONGEST KILL", x + 16.f, y + 12.f, 11, DIM);
        if (m_log && !m_log->strongest.empty()) {
            txtFit(m_log->strongest, x + 16.f, y + 32.f, 22, BAD, w - 32.f);
            char b[96];
            std::snprintf(b, sizeof b, "%s%s%.0f HP - SECTOR %02d", m_log->strongestKind.c_str(), m_log->strongestKind.empty() ? "" : " - ",
                m_log->strongestHp, m_log->strongestSector + 1);
            txt(b, x + 16.f, y + 66.f, 11, LABEL);
        }
        else txt("NONE YET", x + 16.f, y + 34.f, 18, DEAD);
    }


    // ========================================================================
    // INPUT
    // ========================================================================
    //  LMB press on an item   -> it can be dragged; move 6 px and it follows the cursor
    //  LMB release (dragging) -> dropped on the slot under the cursor, else snaps back
    //  LMB click (no drag)    -> pick / place / pick-again = quick fit (6.0 behaviour)
    //  RMB on an item         -> the action menu
    //  1..8 with a pick       -> to that belt slot
    //  Esc                    -> closes the top popup first, then the screen

    /// The item being looked at: dragged, in a popup, picked, or under the mouse.
    inv::Loc lookLoc() const {
        if (m_dragging) return m_press;
        if (m_infoOpen) return m_infoLoc;
        if (m_menuOpen) return m_menuLoc;
        if (m_splitOpen) return m_splitLoc;
        if (m_sel.valid()) return m_sel;
        return hit(mouse());
    }

    void closePopups() { m_menuOpen = false; m_splitOpen = false; m_infoOpen = false; }
    bool anyPopup() const { return m_menuOpen || m_splitOpen || m_infoOpen; }

    /// Esc: the top popup first. True if one was closed.
    bool escPopup() {
        if (m_splitOpen) { m_splitOpen = false; sfx("term.select"); return true; }
        if (m_infoOpen) { m_infoOpen = false; sfx("term.page.close"); return true; }
        if (m_menuOpen) { m_menuOpen = false; return true; }
        if (m_dragging) { cancelDrag(); return true; }
        if (m_sel.valid()) { m_sel = {}; return true; }
        return false;
    }

    void cancelDrag() {
        if (!m_dragging) return;
        m_dragging = false;
        m_snapT = 0.18f;
        m_snapFrom = m_dragPos;
        m_snapLoc = m_press;
        m_press = {};
    }

    void handleInput() {
        const sf::Vector2f m = mouse();
        const bool down = m_ui.leftDown();
        const bool pressed = down && !m_prevLeft;
        const bool released = !down && m_prevLeft;
        m_prevLeft = down;
        const bool rPressed = m_ui.rightEdge();
        if (pressed || rPressed) { m_hoverLoc = {}; m_hoverT = 0.f; }   // a click puts the card away

        // ---- popups take everything while open ----
        if (m_splitOpen) { splitInput(m, down, pressed); return; }
        if (m_infoOpen) {
            if ((pressed && !infoRect().has(m)) || rPressed || (pressed && infoClose().has(m))) { m_infoOpen = false; sfx("term.page.close"); }
            return;
        }
        if (m_menuOpen) {
            if (pressed || rPressed) {
                const int o = menuHit(m);
                if (o >= 0 && pressed) runMenu(o);
                else if (o < 0) m_menuOpen = false;
            }
            return;
        }

        // ---- drag in progress ----
        if (m_press.valid() && down) {
            const sf::Vector2f d = m - m_pressPos;
            if (!m_dragging && d.x * d.x + d.y * d.y > 36.f) {
                m_dragging = true;
                m_sel = m_press;
                m_dragPos = m;
                sfx("term.hover");
            }
        }
        if (released && m_dragging) {
            const inv::Loc to = hit(m);
            const inv::Loc from = m_press;
            m_dragging = false;
            m_press = {};
            if (to.valid() && to != from && tryMove(from, to)) { m_sel = {}; return; }
            m_snapT = 0.18f; m_snapFrom = m_dragPos; m_snapLoc = from;
            m_sel = {};
            if (to.valid() && to != from) return;   // tryMove said why
            return;
        }

        // ---- tabs (one side panel at a time: the window moves over for it) ----
        for (int pg = 0; pg < (armoryOn() ? 3 : 2); ++pg) if (pressed && leftTab(pg).has(m)) {
            if (m_leftOpen && m_leftPage == pg) m_leftOpen = false;
            else { m_leftOpen = true; m_leftPage = pg; m_rightOpen = false; }
            sfx("term.select");
            return;
        }
        // the fabricator's buttons live inside the left panel
        if (pressed && m_leftOpen && m_leftPage == 1 && m_leftT > 0.9f) {
            const std::vector<int> cs = craftables();
            for (int i = 0; i < static_cast<int>(cs.size()); ++i) if (craftBtn(i).has(m)) { startCraft(cs[i]); return; }
        }
        if ((pressed || rPressed) && m_leftOpen && m_leftPage == 2 && armoryOn() && m_leftT > 0.9f
            && m.x < 0.f && m.x > leftX()) { armoryInput(m, pressed, rPressed); return; }
        if (pressed && rightTab().has(m)) { m_rightOpen = !m_rightOpen; if (m_rightOpen) m_leftOpen = false; sfx("term.select"); return; }
        if (m.x < 0.f || m.x > CW) { if (released) m_press = {}; return; }   // outside the window

        // ---- Primary A / B ----
        for (int l = 0; l < 2; ++l) if (pressed && abRect(l).has(m)) {
            if (m_inv->activePrimary != l) { m_inv->activePrimary = l; sfx("term.refit.mount"); }
            if (m_sel.kind == inv::Loc::Fitted && (m_sel.idx == inv::FIT_PRIMARY_A || m_sel.idx == inv::FIT_PRIMARY_B)) m_sel = {};
            return;
        }

        const inv::Loc under = hit(m);

        // ---- 1..8 with a pick: to the belt ----
        for (int b = 0; b < static_cast<int>(m_inv->belt.size()) && b < 8; ++b) {
            const sf::Keyboard::Key k = static_cast<sf::Keyboard::Key>(static_cast<int>(sf::Keyboard::Key::Num1) + b);
            if (m_ui.keyEdge(k) && m_sel.valid()) {
                const inv::Item* it = m_inv->at(m_sel);
                const inv::ItemDef* d = it ? m_inv->def(*it) : nullptr;
                if (!d) break;
                if (d->slot != inv::Slot::Consumable) { say("THE BELT TAKES CONSUMABLES ONLY", true); sfx("term.sealed"); break; }
                tryMove(m_sel, { inv::Loc::Belt, b });
                break;
            }
        }

        // ---- RMB: the action menu ----
        if (rPressed && under.valid()) {
            const inv::Item* it = m_inv->at(under);
            const bool real = it && !it->empty();
            const bool ghost = !real && under.kind == inv::Loc::Fitted && m_inv->effectiveDef(under.idx) >= 0;
            if (real || ghost) openMenu(under, m);
            return;
        }

        // ---- LMB press: maybe a drag ----
        if (pressed) {
            const inv::Item* it = under.valid() ? m_inv->at(under) : nullptr;
            if (it && !it->empty()) { m_press = under; m_pressPos = m; }
            else m_press = {};
            m_clickLoc = under;
            return;
        }
        if (!released) return;

        // ---- LMB click (no drag): pick / place / quick fit ----
        m_press = {};
        const inv::Loc at = m_clickLoc;
        m_clickLoc = {};
        if (at != under) return;                     // pressed on one thing, released on another
        if (!under.valid()) { m_sel = {}; return; }
        inv::Item* it = m_inv->at(under);
        const bool hasItem = it && !it->empty();
        if (!m_sel.valid()) { m_sel = under; if (hasItem) sfx("term.hover"); return; }
        if (m_sel == under) {
            if (!hasItem) { m_sel = {}; return; }
            quickFit(under);
            return;
        }
        const inv::Item* src = m_inv->at(m_sel);
        if (!src || src->empty()) { m_sel = hasItem ? under : inv::Loc{}; return; }
        if (!tryMove(m_sel, under, hasItem) && hasItem) { m_sel = under; sfx("term.hover"); }
    }

    void quickFit(const inv::Loc& l) {
        const inv::Loc to = m_inv->quickFitTarget(l);
        if (!to.valid()) { say(l.kind == inv::Loc::Fitted ? "THE HOLD IS FULL" : "NOWHERE TO PUT IT", true); sfx("term.sealed"); return; }
        tryMove(l, to);
    }

    // ---- the action menu ----
    enum MenuAct { A_EQUIP, A_TAKE_OFF, A_USE, A_TO_BELT, A_TO_HOLD, A_SPLIT, A_INFO, A_SCRAP, A_DROP };
    struct MenuOpt { MenuAct act; std::string label; bool enabled; std::string why; };

    void openMenu(const inv::Loc& l, sf::Vector2f at) {
        m_menuLoc = l;
        m_menuOpts.clear();
        const inv::Item* it = m_inv->at(l);
        const bool real = it && !it->empty();
        const inv::ItemDef* d = real ? m_inv->def(*it) : nullptr;
        const bool fitted = l.kind == inv::Loc::Fitted;
        if (d && d->slot == inv::Slot::Consumable) {
            m_menuOpts.push_back({ A_USE, "USE", true, "" });
            if (l.kind == inv::Loc::Belt) m_menuOpts.push_back({ A_TO_HOLD, "MOVE TO HOLD", m_inv->quickFitTarget(l).valid(), "HOLD FULL" });
            else m_menuOpts.push_back({ A_TO_BELT, "PUT ON BELT", m_inv->quickFitTarget(l).valid(), "BELT FULL" });
            if (it->count > 1) m_menuOpts.push_back({ A_SPLIT, "DIVIDE STACK", true, "" });
        }
        else if (d && d->slot == inv::Slot::Material) {   // 7.0: materials only sort, split, scrap, drop
            if (it->count > 1) m_menuOpts.push_back({ A_SPLIT, "DIVIDE STACK", true, "" });
        }
        else if (d && fitted) {
            m_menuOpts.push_back({ A_TAKE_OFF, "TAKE OFF", !m_locked && m_inv->quickFitTarget(l).valid(), m_locked ? "IN COMBAT" : "HOLD FULL" });
        }
        else if (d) {
            m_menuOpts.push_back({ A_EQUIP, "EQUIP", !m_locked, "IN COMBAT" });
        }
        m_menuOpts.push_back({ A_INFO, "INFO", true, "" });
        if (d && d->slot != inv::Slot::Consumable) {   // 7.0: gear and materials scrap into scrap (+ a material)
            const Salvage s = salvageOf(*it, d);
            m_menuOpts.push_back({ A_SCRAP, "SCRAP  +" + std::to_string(s.scrap), !(fitted && m_locked), "IN COMBAT" });
        }
        if (d) m_menuOpts.push_back({ A_DROP, it->count > 1 ? "DROP STACK" : "DROP", !(fitted && m_locked), "IN COMBAT" });
        const float w = 250.f, h = 40.f + m_menuOpts.size() * 32.f;
        m_menuPos = { std::clamp(at.x + 8.f, 8.f, CW - w - 8.f), std::clamp(at.y + 8.f, 80.f, CH - h - 8.f) };
        m_menuOpen = true;
        m_menuT = 0.f;
        m_sel = l;
        sfx("term.hover");
    }

    R menuRect() const { return { m_menuPos.x, m_menuPos.y, 250.f, 40.f + m_menuOpts.size() * 32.f }; }
    R menuRow(int i) const { return { m_menuPos.x + 4.f, m_menuPos.y + 36.f + i * 32.f, 242.f, 30.f }; }
    int menuHit(sf::Vector2f m) const {
        for (int i = 0; i < static_cast<int>(m_menuOpts.size()); ++i) if (menuRow(i).has(m)) return i;
        return menuRect().has(m) ? -2 : -1;
    }

    void runMenu(int i) {
        if (i < 0 || i >= static_cast<int>(m_menuOpts.size())) return;
        const MenuOpt& o = m_menuOpts[i];
        if (!o.enabled) { say(o.label + ": " + o.why, true); sfx("term.sealed"); return; }
        const inv::Loc l = m_menuLoc;
        m_menuOpen = false;
        switch (o.act) {
        case A_EQUIP: case A_TAKE_OFF: case A_TO_BELT: case A_TO_HOLD: quickFit(l); break;
        case A_USE:
            if (m_useFn) {
                std::string why;
                if (m_useFn(l, why)) say("USED " + nameAt(l), false);
                else { say(why.empty() ? "CAN'T USE IT NOW" : why, true); sfx("term.sealed"); }
            }
            break;
        case A_SPLIT: {
            const inv::Item* it = m_inv->at(l);
            if (!it || it->count < 2) break;
            m_splitLoc = l; m_splitOpen = true; m_splitN = it->count / 2; m_splitDrag = false;
            sfx("term.select");
            break;
        }
        case A_INFO: m_infoLoc = l; m_infoOpen = true; m_infoT = 0.f; sfx("term.page.open"); break;
        case A_SCRAP: scrapAt(l); break;
        case A_DROP: {
            inv::Item* it = m_inv->at(l);
            if (!it || it->empty()) break;
            const inv::Item copy = *it;
            const std::string n = nameAt(l);
            m_inv->drop(l);
            if (m_dropFn) m_dropFn(copy);
            if (m_sel == l) m_sel = {};
            say("DROPPED " + n, false);
            sfx("term.page.close");
            break;
        }
        }
    }

    // ---- SCRAP (7.0) ----
    // Gear breaks down into scrap plus a material by type (items.lua ->
    // inventory.salvage). Materials do nothing yet: they wait for crafting,
    // and they scrap for scrap themselves. Purple items also give Void residue.
    struct Salvage { int scrap = 0; std::vector<std::pair<int, int>> mats; };

    /// The material an item breaks into: its own `salvage = "..."`, else by type.
    std::string salvageMat(const inv::ItemDef* d) const {
        if (!d->salvage.empty()) return d->salvage;
        if (d->origin == "CULTIST") return "material_void_residue";
        switch (d->slot) {
        case inv::Slot::Plating: case inv::Slot::Core: return "material_alloy";
        case inv::Slot::Deflector: case inv::Slot::Rig: return "material_circuits";
        default: break;
        }
        std::string kind;
        if (m_lua) {
            sol::optional<sol::table> row = (*m_lua)["items"][d->key];
            if (row) { sol::optional<sol::table> w = (*row)["weapon"]; if (w) kind = (*w)["kind"].get_or(std::string()); }
        }
        if (kind.empty() || kind == "arc" || kind == "chain" || kind == "beam" || kind == "rail" || kind == "graviton")
            return "material_circuits";   // the stock plasma and Rift are energy too
        return "material_alloy";
    }

    Salvage salvageOf(const inv::Item& it, const inv::ItemDef* d) const {
        Salvage s;
        if (!d || !m_lua) return s;
        if (d->slot == inv::Slot::Material) { s.scrap = std::max(1, d->value) * std::max(1, it.count); return s; }
        sol::optional<sol::table> sv = (*m_lua)["inventory"]["salvage"];
        const int t = std::clamp(static_cast<int>(it.tier), 0, 4);
        static const int defScrap[5] = { 6, 12, 22, 40, 65 }, defMat[5] = { 1, 1, 2, 3, 4 };
        s.scrap = sv ? (*sv)["scrap"][t + 1].get_or(defScrap[t]) : defScrap[t];
        const int n = sv ? (*sv)["materials"][t + 1].get_or(defMat[t]) : defMat[t];
        const std::string key = salvageMat(d);
        const int mid = m_inv->cat->idOf(key);
        if (mid >= 0 && n > 0) s.mats.push_back({ mid, n });
        if (t >= 4 && key != "material_void_residue") {   // Void-touched (Purple)
            const int vid = m_inv->cat->idOf("material_void_residue");
            if (vid >= 0) s.mats.push_back({ vid, 1 });
        }
        return s;
    }

    void scrapAt(const inv::Loc& l) {
        inv::Item* it = m_inv->at(l);
        const inv::ItemDef* d = it ? m_inv->def(*it) : nullptr;
        if (!d || !m_em) return;
        const Salvage s = salvageOf(*it, d);
        const std::string name = d->name;
        m_inv->drop(l);
        int extra = 0;
        std::string got;
        for (const auto& [mid, n] : s.mats) {
            const inv::ItemDef* md = m_inv->cat->get(mid);
            if (!md) continue;
            if (m_inv->add(m_inv->cat->make(mid, 0, m_inv->rng, n))) got += "  +" + std::to_string(n) + " " + md->name;
            else extra += n * std::max(1, md->value);   // no room: it goes to scrap
        }
        m_em->scrap += s.scrap + extra;
        if (m_sel == l) m_sel = {};
        m_hoverLoc = {};
        say("SCRAPPED " + name + ":  +" + std::to_string(s.scrap + extra) + " SCRAP" + got, false);
        sfx("salvage.break");
    }

    std::string nameAt(const inv::Loc& l) const {
        const inv::Item* it = const_cast<inv::Inventory*>(m_inv)->at(l);
        const inv::ItemDef* d = it ? m_inv->def(*it) : nullptr;
        return d ? d->name : std::string("IT");
    }

    // ---- divide stack ----
    R splitRect() const { return { CW * 0.5f - 230.f, CH * 0.5f - 100.f, 460.f, 200.f }; }
    R splitTrack() const { const R r = splitRect(); return { r.x + 40.f, r.y + 96.f, r.w - 80.f, 10.f }; }
    R splitOk() const { const R r = splitRect(); return { r.x + r.w - 220.f, r.y + r.h - 48.f, 96.f, 32.f }; }
    R splitCancel() const { const R r = splitRect(); return { r.x + r.w - 112.f, r.y + r.h - 48.f, 96.f, 32.f }; }
    R splitMinus() const { const R r = splitRect(); return { r.x + 24.f, r.y + r.h - 48.f, 32.f, 32.f }; }
    R splitPlus() const { const R r = splitRect(); return { r.x + 64.f, r.y + r.h - 48.f, 32.f, 32.f }; }

    void splitInput(sf::Vector2f m, bool down, bool pressed) {
        const inv::Item* it = m_inv->at(m_splitLoc);
        if (!it || it->count < 2) { m_splitOpen = false; return; }
        const int maxN = it->count - 1;
        const R tr = splitTrack();
        if (pressed && R{ tr.x - 10.f, tr.y - 14.f, tr.w + 20.f, tr.h + 28.f }.has(m)) m_splitDrag = true;
        if (!down) m_splitDrag = false;
        if (m_splitDrag) {
            const float f = std::clamp((m.x - tr.x) / tr.w, 0.f, 1.f);
            m_splitN = std::clamp(1 + static_cast<int>(std::round(f * (maxN - 1))), 1, maxN);
        }
        if (m_ui.keyEdge(sf::Keyboard::Key::Left) || (pressed && splitMinus().has(m))) m_splitN = std::max(1, m_splitN - 1);
        if (m_ui.keyEdge(sf::Keyboard::Key::Right) || (pressed && splitPlus().has(m))) m_splitN = std::min(maxN, m_splitN + 1);
        const bool ok = m_ui.keyEdge(sf::Keyboard::Key::Enter) || (pressed && splitOk().has(m));
        if (pressed && splitCancel().has(m)) { m_splitOpen = false; sfx("term.select"); return; }
        if (ok) {
            if (m_inv->split(m_splitLoc, m_splitN)) { say("DIVIDED THE STACK", false); sfx("term.select"); }
            else { say("NO FREE SLOT FOR THE NEW STACK", true); sfx("term.sealed"); }
            m_splitOpen = false;
        }
    }

    // ---- info window ----
    R infoRect() const { return { CW * 0.5f - 540.f, CH * 0.5f - 300.f, 1080.f, 600.f }; }
    R infoClose() const { const R r = infoRect(); return { r.x + r.w - 52.f, r.y + 14.f, 38.f, 34.f }; }

    /// Selection ring (amber, pulsing), or a valid target for the pick / the drag.
    void ring(const inv::Loc& here, const R& r) {
        const float p = 0.65f + 0.35f * std::sin(m_time * 6.f);
        const bool target = (m_dragging && hit(mouse()) == here && canDropHere(here));
        if (target) outline(T(), r.x - 4.f, r.y - 4.f, r.w + 8.f, r.h + 8.f, GOOD, 2.f);
        else if (m_sel == here && !m_dragging) outline(T(), r.x - 3.f, r.y - 3.f, r.w + 6.f, r.h + 6.f, ui::alpha(ui::AMBER, p), 2.f);
        else if (canDropHere(here)) outline(T(), r.x - 2.f, r.y - 2.f, r.w + 4.f, r.h + 4.f, ui::alpha(ui::AMBER, 0.45f), 1.f);
        else if (r.has(mouse()) && !anyPopup()) outline(T(), r.x - 2.f, r.y - 2.f, r.w + 4.f, r.h + 4.f, LINE_MID, 1.f);
    }

    // ========================================================================
    // THE HOLOGRAPHIC CARD (7.0)
    // ========================================================================
    // Hold the mouse on an item (inventory.hover_delay, 1 s) and a card unfolds
    // beside it: a line grows out from the item, the card opens up from that
    // line, then its text flickers in. Big numbers first (DPS and per shot for
    // a gun; the slot's two main stats for the rest), red / green against
    // what's fitted, then the rolls and the full comparison. RMB's action menu
    // opens the same way.

    float hoverDelay() const { return m_lua ? (*m_lua)["inventory"]["hover_delay"].get_or(1.f) : 1.f; }

    /// Something to show at `l`: a real item, or the stock gear in an empty slot.
    bool showable(const inv::Loc& l) const {
        const inv::Item* it = const_cast<inv::Inventory*>(m_inv)->at(l);
        if (it && !it->empty()) return true;
        return l.kind == inv::Loc::Fitted && m_inv->effectiveDef(l.idx) >= 0;
    }

    void tickHover(float dt) {
        inv::Loc under;
        const sf::Vector2f m = mouse();
        const bool calm = interactive() && !anyPopup() && !m_dragging && !m_ui.leftDown()
            && !sf::Mouse::isButtonPressed(sf::Mouse::Button::Right) && m.x >= 0.f && m.x <= CW;
        if (calm) under = hit(m);
        if (under.valid() && !showable(under)) under = {};
        if (under != m_hoverLoc) { m_hoverLoc = under; m_hoverT = 0.f; }
        else if (under.valid()) m_hoverT += dt;
    }

    /// The holographic frame: a line grows from the anchor side, the panel
    /// opens up from it, a sweep runs down. Returns the content's fade (0..1).
    float holoFrame(const R& r, float t, sf::Color edge, bool fromLeft) {
        const float TL = 0.09f, TH = 0.13f;
        const float wk = ease(t / TL), hk = ease((t - TL) / TH);
        if (wk <= 0.f) return 0.f;
        sf::RenderTarget& g = T();
        const float w = std::max(2.f, r.w * wk);
        const float x = fromLeft ? r.x : r.x + r.w - w;
        const float h = std::max(2.f, r.h * hk);
        const float y = r.y + (r.h - h) * 0.5f;
        if (hk <= 0.f) {   // just the line
            ui::fill(g, x, y - 1.f, w, 3.f, ui::alpha(edge, 0.95f));
            ui::fill(g, fromLeft ? x + w - 6.f : x, y - 2.f, 6.f, 5.f, sf::Color(255, 255, 255, 230));
            return 0.f;
        }
        ui::fill(g, x + 8.f, y + 10.f, w, h, sf::Color(0, 0, 0, 120));                 // shadow
        ui::fill(g, x, y, w, h, sf::Color(5, 13, 19, 250));                            // glass
        for (float sy = y + 2.f; sy < y + h; sy += 4.f) ui::fill(g, x, sy, w, 1.f, sf::Color(40, 245, 255, 9));   // scanlines
        ui::fill(g, x, y, w, 24.f * hk, sf::Color(edge.r, edge.g, edge.b, 22));        // a glow along the top
        outline(g, x, y, w, h, ui::alpha(edge, 0.85f), 1.f);
        const float c = 14.f;                                                          // corner brackets
        ui::fill(g, x - 2.f, y - 2.f, c, 2.f, edge); ui::fill(g, x - 2.f, y - 2.f, 2.f, c, edge);
        ui::fill(g, x + w + 2.f - c, y - 2.f, c, 2.f, edge); ui::fill(g, x + w, y - 2.f, 2.f, c, edge);
        ui::fill(g, x - 2.f, y + h, c, 2.f, edge); ui::fill(g, x - 2.f, y + h + 2.f - c, 2.f, c, edge);
        ui::fill(g, x + w + 2.f - c, y + h, c, 2.f, edge); ui::fill(g, x + w, y + h + 2.f - c, 2.f, c, edge);
        const float sweep = std::fmod((t - TL) * 1.6f, 1.f);                           // a sweep running down
        ui::fill(g, x, y + h * sweep, w, 2.f, sf::Color(40, 245, 255, static_cast<std::uint8_t>(t < 0.6f ? 70 : 22)));
        if (hk < 1.f) return 0.f;
        float a = std::clamp((t - TL - TH) / 0.10f, 0.f, 1.f);
        if (t < TL + TH + 0.16f) a *= (std::fmod(t * 37.f, 1.f) < 0.25f) ? 0.45f : 1.f;   // flicker in
        return a;
    }

    void drawHolo() {
        if (!m_hoverLoc.valid() || anyPopup() || m_dragging) return;
        const float t = m_hoverT - hoverDelay();
        if (t < 0.f) return;
        const R cell = rectOf(m_hoverLoc);
        const float H = holoBody(0.f, 0.f, false);
        if (H <= 0.f) return;
        bool fromLeft = true;
        float x = cell.x + cell.w + 16.f;
        if (x + HOLO_W > CW - 8.f) { x = cell.x - 16.f - HOLO_W; fromLeft = false; }
        x = std::clamp(x, 8.f, CW - HOLO_W - 8.f);
        const float y = std::clamp(cell.y - 12.f, 80.f, CH - H - 8.f);
        const inv::Item* it = m_inv->at(m_hoverLoc);
        const inv::ItemDef* d = (it && !it->empty()) ? m_inv->def(*it) : nullptr;
        sf::Color edge = ui::CYAN;
        if (d) edge = d->rakshari() ? sf::Color(210, 86, 43) : tierColor(*it, d);
        if (edge.r + edge.g + edge.b < 200) edge = ui::CYAN;   // grey / stock: the terminal's cyan
        const float a = holoFrame({ x, y, HOLO_W, H }, t, edge, fromLeft);
        if (a <= 0.f) return;
        m_fadeK = a;
        holoBody(x, y, true);
        m_fadeK = 1.f;
    }

    /// The card's content at (x0, y0). draw = false only measures. Returns its height.
    float holoBody(float x0, float y0, bool draw) {
        const inv::Loc l = m_hoverLoc;
        const inv::Item* it = m_inv->at(l);
        inv::Item ghost;
        const inv::ItemDef* d = (it && !it->empty()) ? m_inv->def(*it) : nullptr;
        bool stock = false;
        if (!d && l.kind == inv::Loc::Fitted) {
            const int e = m_inv->effectiveDef(l.idx);
            if (e >= 0) { ghost = inv::Item{ e, 255, 1 }; it = &ghost; d = m_inv->cat->get(e); stock = true; }
        }
        if (!d) return 0.f;
        const bool gear = d->slot != inv::Slot::Consumable && d->slot != inv::Slot::Material;
        const float px = x0 + 18.f, pw = HOLO_W - 36.f;
        float y = y0 + 16.f;

        // ---- head ----
        if (draw) {
            if (m_fadeK > 0.5f) itemSquare({ px, y, 64.f, 64.f }, *it, d, 0.8f, stock);
            txtFit(d->name, px + 80.f, y + 2.f, 17, ui::TEXT, pw - 80.f);
            std::string sub = tierName(*it, d), third = d->origin == "STOCK" ? std::string("STOCK GEAR") : d->origin;
            if (gear) { char lb[24]; std::snprintf(lb, sizeof lb, " - LOAD %g", d->load); sub += std::string(" - ") + inv::slotName(d->slot) + lb; }
            else if (d->slot == inv::Slot::Material) { sub += " - FOR CRAFTING"; third = "STACKS TO " + std::to_string(d->maxStack) + " IN THE HOLD"; }
            else { sub += " - BELT KEYS 1-8"; third = "STACKS TO " + std::to_string(d->maxStack); }
            txtFit(sub, px + 80.f, y + 28.f, 11, tierText(*it, d), pw - 80.f, 9);
            txtFit(third, px + 80.f, y + 46.f, 10, DIM, pw - 80.f, 8);
        }
        y += 76.f;
        if (draw) ui::fill(T(), px, y, pw, 1.f, fade(LINE_MID));
        y += 12.f;

        // ---- big numbers ----
        if (gear) {
            const std::vector<Big> big = bigFor(l, stock);
            if (!big.empty()) {
                const float cw = pw / static_cast<float>(big.size());
                bool anyDelta = false;
                for (size_t i = 0; i < big.size(); ++i) {
                    const float bx = px + cw * i;
                    if (draw) {
                        txt(big[i].label, bx, y, 10, DIM);
                        txt(big[i].value, bx, y + 14.f, 30, i == 0 ? ui::TEXT : LABEL);
                        if (big[i].hasDelta) txt(big[i].delta, bx, y + 52.f, 12, big[i].better ? GOOD : BAD);
                    }
                    anyDelta = anyDelta || big[i].hasDelta;
                }
                y += anyDelta ? 72.f : 54.f;
                if (anyDelta && draw) txtR(l.kind == inv::Loc::Fitted ? "VS AN EMPTY SLOT" : "VS FITTED", px + pw, y - 20.f, 9, DEAD);
            }
        }

        // ---- the line ----
        y = wrap(d->desc.empty() || gear ? d->line : d->desc, px, y, pw, 11, gear ? GOOD : LABEL, 3, draw) + 2.f;
        if (d->slot == inv::Slot::Consumable) {
            if (draw) txt("CARRIED " + std::to_string(m_inv->countOf(it->def)), px, y, 11, LABEL);
            y += 20.f;
        }
        else if (d->slot == inv::Slot::Material) {
            char b[64]; std::snprintf(b, sizeof b, "SCRAPS FOR %d EACH - CARRIED %d", std::max(1, d->value), m_inv->countOf(it->def));
            if (draw) txt(b, px, y, 11, MAT_T);
            y += 20.f;
        }

        // ---- rolls ----
        if (gear && it->nRolls > 0) {
            y += 4.f;
            if (draw) { txt("ROLLS", px, y, 10, ui::CYAN); ui::fill(T(), px, y + 15.f, pw, 1.f, fade(LINE_LOW)); }
            y += 20.f;
            const int shown = std::min(static_cast<int>(it->nRolls), 6);
            for (int i = 0; i < shown; ++i) {
                const inv::Roll& ro = it->rolls[i];
                if (draw) {
                    txtFit(inv::statInfo(ro.stat).name, px, y, 11, ro.bonus ? sf::Color(236, 196, 90) : LABEL, pw - 90.f);
                    txtR(inv::fmtRoll(ro.stat, ro.value), px + pw, y, 11, ro.value < 0.f ? BAD : GOOD);
                }
                y += 17.f;
            }
            if (it->nRolls > shown) { if (draw) txt("+" + std::to_string(it->nRolls - shown) + " MORE - RMB > INFO", px, y, 9, DIM); y += 15.f; }
        }

        // ---- the comparison ----
        if (gear && !stock) {
            const std::vector<Delta> dl = compareFor(l);
            y += 6.f;
            if (draw) {
                txt(l.kind == inv::Loc::Fitted ? "IF YOU TAKE IT OFF" : "IF YOU FIT IT", px, y, 10, ui::AMBER);
                ui::fill(T(), px, y + 15.f, pw, 1.f, fade(sf::Color(74, 58, 0)));
            }
            y += 20.f;
            if (dl.empty()) { if (draw) txt("NO CHANGE", px, y, 11, DIM); y += 17.f; }
            for (size_t i = 0; i < dl.size() && i < 6; ++i) {
                if (draw) {
                    txtFit(dl[i].name, px, y, 11, LABEL, pw - 170.f);
                    txtR(dl[i].from, px + pw - 92.f, y, 11, DIM);
                    txt(">", px + pw - 84.f, y, 11, DEAD);
                    txtR(dl[i].to, px + pw, y, 11, dl[i].better ? GOOD : BAD);
                }
                y += 17.f;
            }
        }

        // ---- foot ----
        y += 6.f;
        if (draw) {
            std::string hint = "[RMB] ACTIONS   [DRAG] MOVE";
            if (stock) hint = "STOCK GEAR - FIT SOMETHING TO REPLACE IT";
            else if (l.kind == inv::Loc::Fitted && m_locked) hint = "FITTING LOCKED - IN COMBAT";
            txtFit(hint, px, y, 9, l.kind == inv::Loc::Fitted && m_locked ? sf::Color(255, 120, 90) : DEAD, pw, 8);
        }
        y += 22.f;
        return y - y0;
    }

    // ---- big numbers ----
    struct Big { std::string label, value, delta; bool hasDelta = false, better = true; };

    static const inv::StatLine* lineOf(const std::vector<inv::StatLine>& v, const char* sec, int nth) {
        int n = 0;
        for (const auto& s : v) if (std::string(s.section) == sec && n++ == nth) return &s;
        return nullptr;
    }
    static const inv::StatLine* lineNamed(const std::vector<inv::StatLine>& v, const char* sec, const char* name) {
        for (const auto& s : v) if (std::string(s.section) == sec && std::string(s.name) == name) return &s;
        return nullptr;
    }

    /// The item's main numbers as the ship would fly them, and the change.
    /// Not fitted: with it fitted vs now. Fitted: with it vs without it.
    std::vector<Big> bigFor(const inv::Loc& l, bool stock) const {
        std::vector<Big> out;
        if (!m_lua) return out;
        const int defId = stock ? m_inv->effectiveDef(l.idx) : (m_inv->at(l) ? m_inv->at(l)->def : -1);
        const inv::ItemDef* d = m_inv->cat->get(defId);
        if (!d) return out;
        inv::Inventory with = *m_inv, without = *m_inv;
        const bool fitted = l.kind == inv::Loc::Fitted;
        if (fitted && (l.idx == inv::FIT_PRIMARY_A || l.idx == inv::FIT_PRIMARY_B)) {
            with.activePrimary = without.activePrimary = (l.idx == inv::FIT_PRIMARY_B ? 1 : 0);
        }
        bool delta = !stock;
        if (fitted && !stock) {
            const inv::Loc to = without.quickFitTarget(l);
            if (!(to.valid() && without.move(l, to))) without.drop(l);
        }
        else if (!fitted) {
            const inv::Loc to = with.quickFitTarget(l);
            if (!(to.valid() && with.move(l, to))) delta = false;
        }
        const auto A = statsFor(with), B = statsFor(without);
        const auto fmt0 = [](float v) { char b[24]; std::snprintf(b, sizeof b, v < 10.f ? "%.1f" : "%.0f", v); return std::string(b); };
        const auto push = [&](const char* label, float a, float b, bool higher, const inv::StatLine* fmtl) {
            Big g;
            g.label = label;
            g.value = fmtl ? inv::fmtLine(*fmtl, a) : fmt0(a);
            const float dd = a - b;
            g.hasDelta = delta && std::fabs(dd) > 0.005f * std::max(1.f, std::fabs(b));
            if (g.hasDelta) {
                if (fmtl) g.delta = inv::fmtDelta(*fmtl, dd);
                else { char q[24]; std::snprintf(q, sizeof q, std::fabs(dd) < 10.f ? "%+.1f" : "%+.0f", dd); g.delta = q; }
                g.better = (dd > 0.f) == higher;
            }
            out.push_back(g);
        };
        switch (d->slot) {
        case inv::Slot::Primary: {
            const inv::StatLine *da = lineOf(A, "PRIMARY", 0), *ia = lineOf(A, "PRIMARY", 1);
            const inv::StatLine *db = lineOf(B, "PRIMARY", 0), *ib = lineOf(B, "PRIMARY", 1);
            if (!da || !ia || !db || !ib) break;
            const bool heldA = std::string(da->name) == "DAMAGE / S", heldB = std::string(db->name) == "DAMAGE / S";
            const auto dps = [](float dmg, float iv, bool held) { return held ? dmg : dmg / std::max(0.01f, iv); };
            const auto shot = [](float dmg, float iv, bool held) { return held ? dmg * iv : dmg; };
            push("DPS", dps(da->value, ia->value, heldA), dps(db->value, ib->value, heldB), true, nullptr);
            push(heldA ? "PER TICK" : "PER SHOT", shot(da->value, ia->value, heldA), shot(db->value, ib->value, heldB), true, nullptr);
            break;
        }
        case inv::Slot::Heavy: {
            const inv::StatLine *a1 = lineNamed(A, "HEAVY", "DAMAGE"), *b1 = lineNamed(B, "HEAVY", "DAMAGE");
            const inv::StatLine *a2 = lineNamed(A, "HEAVY", "COOLDOWN"), *b2 = lineNamed(B, "HEAVY", "COOLDOWN");
            if (a1 && b1) push("DAMAGE", a1->value, b1->value, true, a1);
            if (a2 && b2) push("COOLDOWN", a2->value, b2->value, false, a2);
            break;
        }
        case inv::Slot::Plating: case inv::Slot::Deflector: case inv::Slot::Core: {
            const char* sec[2]; const char* nm[2]; const char* lab[2];
            if (d->slot == inv::Slot::Plating) { sec[0] = sec[1] = "HULL & SHIELD"; nm[0] = "MAX HULL"; nm[1] = "RESISTANCE"; lab[0] = "MAX HULL"; lab[1] = "RESIST"; }
            else if (d->slot == inv::Slot::Deflector) { sec[0] = sec[1] = "HULL & SHIELD"; nm[0] = "SHIELD"; nm[1] = "SHIELD REGEN"; lab[0] = "SHIELD"; lab[1] = "REGEN"; }
            else { sec[0] = "ENERGY"; nm[0] = "POOL"; lab[0] = "ENERGY"; sec[1] = "FLIGHT & DEFENCE"; nm[1] = "THRUST"; lab[1] = "THRUST"; }
            for (int i = 0; i < 2; ++i) {
                const inv::StatLine *a = lineNamed(A, sec[i], nm[i]), *b = lineNamed(B, sec[i], nm[i]);
                if (a && b) push(lab[i], a->value, b->value, a->higherBetter, a);
            }
            break;
        }
        default: {   // rigs: the two biggest changes it makes
            std::vector<std::pair<float, size_t>> rel;
            for (size_t i = 0; i < A.size() && i < B.size(); ++i) {
                const float dd = std::fabs(A[i].value - B[i].value);
                if (dd > 0.005f * std::max(1.f, std::fabs(B[i].value))) rel.push_back({ dd / std::max(0.01f, std::fabs(B[i].value)), i });
            }
            std::sort(rel.begin(), rel.end(), [](const auto& p, const auto& q) { return p.first > q.first; });
            for (size_t k = 0; k < rel.size() && k < 2; ++k) {
                const size_t i = rel[k].second;
                push(A[i].name, A[i].value, B[i].value, A[i].higherBetter, &A[i]);
            }
            break;
        }
        }
        return out;
    }

    void drawStats(float x, float y, float w) {
        txt("SHIP STATS", x, y, 20, ui::CYAN);
        const inv::Loc l = lookLoc();
        const std::vector<Delta> preview = compareFor(l);
        txt(preview.empty() ? "FRAME + FITTED GEAR. THE NUMBERS THE SHIP FLIES WITH"
                            : (l.kind == inv::Loc::Fitted ? "AMBER = IF YOU TAKE IT OFF" : "AMBER = IF YOU FIT IT"),
            x, y + 28.f, 10, preview.empty() ? DIM : ui::AMBER);
        y += 50.f;
        if (!m_em) return;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) { txt("SHIP DESTROYED", x, y, 14, sf::Color(255, 60, 40)); return; }

        const std::vector<inv::StatLine> cur = statsFor(*m_inv);
        std::vector<inv::StatLine> hyp;
        if (!preview.empty()) {
            inv::Inventory h = *m_inv;
            const inv::Loc to = h.quickFitTarget(l);
            if (to.valid() && h.move(l, to)) hyp = statsFor(h);
        }
        const char* section = "";
        for (size_t i = 0; i < cur.size(); ++i) {
            const inv::StatLine& s = cur[i];
            if (std::string(section) != s.section) {
                section = s.section;
                y += 4.f;
                txt(section, x, y, 11, ui::CYAN);
                ui::fill(T(), x, y + 15.f, w, 1.f, LINE_LOW);
                y += 17.f;
            }
            txt(s.name, x, y, 11, LABEL);
            txtR(inv::fmtLine(s, s.value), x + w - 96.f, y, 11, ui::TEXT);
            if (i < hyp.size()) {
                const float d = hyp[i].value - s.value;
                if (std::fabs(d) >= 0.005f * std::max(1.f, std::fabs(s.value))) {
                    const bool better = (d > 0.f) == s.higherBetter;
                    const float p = 0.75f + 0.25f * std::sin(m_time * 5.f);
                    txtR(inv::fmtDelta(s, d), x + w, y, 11, ui::alpha(better ? GOOD : BAD, p));
                }
            }
            y += 15.f;
        }
        y += 6.f;
        char b[80];
        std::snprintf(b, sizeof b, "DODGE: %s", dodgeTierText(static_cast<int>(inv::Inventory::bandFor(*m_lua, m_inv->load(), capacityNow()))).c_str());
        txtFit(b, x, y, 11, DIM, w);
    }

    // ========================================================================
    // THE WINDOW AND ITS ANIMATION
    // ========================================================================
    // The screen is a window over the frozen game, not the whole screen:
    // the 1920x1080 layout is drawn into an inset of the letterbox. It opens
    // like the terminal's pages: a line across, then the window unfolds from
    // the centre line, then each part of the layout is revealed in turn (a
    // cover over it fades, a scan line sweeps down). Closing folds it back.

    // 7.0: the window slides up from the bottom of the screen and back down.
    // The canvas view spans the window AND the margins either side, where the
    // panels and their tabs live; the window moves aside for an open panel.
    static constexpr float OPEN_TIME = 0.30f, CLOSE_TIME = 0.26f;

    static float ease(float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3.f - 2.f * x); }
    static float easeOut(float x) { x = std::clamp(x, 0.f, 1.f); const float i = 1.f - x; return 1.f - i * i * i; }

    /// 0 = below the screen, 1 = in place.
    float slide() const {
        if (m_closing) { const float x = std::clamp(m_closeT / (CLOSE_TIME - 0.02f), 0.f, 1.f); return 1.f - x * x * x; }
        return easeOut(m_animT / OPEN_TIME);
    }
    /// Reveal of one part of the layout: starts at `t0` after opening, takes `dur`.
    float rev(float t0, float dur = 0.16f) const {
        if (m_closing) return 1.f;
        return ease((m_animT - t0) / dur);
    }
    bool interactive() const { return !m_closing && m_animT > OPEN_TIME; }

    /// The window on the screen (design units).
    R windowRect() const {
        const float w = CW * SCALE, h = CH * SCALE;
        const float shift = PW * SCALE * 0.5f;
        const float x = (DW - w) * 0.5f + m_shiftT * shift;
        const float y0 = (DH - h) * 0.5f;
        const float y = y0 + (1.f - slide()) * (DH - y0 + 30.f);
        return { x, y, w, h };
    }
    /// Canvas units -> the screen: the window plus a panel's width each side.
    sf::View canvasView() const {
        const float M = PW + TABW;
        const R f = windowRect();
        const sf::FloatRect lb = m_ui.letterbox();
        const float x0 = f.x - M * SCALE, w = (CW + 2.f * M) * SCALE;
        sf::View v(sf::FloatRect({ -M, 0.f }, { CW + 2.f * M, CH }));
        v.setViewport(sf::FloatRect({ lb.position.x + x0 / DW * lb.size.x, lb.position.y + f.y / DH * lb.size.y },
            { w / DW * lb.size.x, f.h / DH * lb.size.y }));
        return v;
    }
    sf::Vector2f mouse() const { return m_mouse; }

    /// A cover over part of the layout that fades as it is revealed.
    void cover(const R& r, float e) {
        if (e >= 0.999f) return;
        ui::fill(T(), r.x, r.y, r.w, r.h, sf::Color(PANEL.r, PANEL.g, PANEL.b, static_cast<std::uint8_t>(255.f * (1.f - e))));
        if (e > 0.02f) ui::fill(T(), r.x, r.y + r.h * e - 1.f, r.w, 2.f, ui::alpha(ui::CYAN, 0.5f * (1.f - e)));
    }

    void drawFrame(float o) {
        sf::RenderTarget& t = T();
        const R f = windowRect();
        outline(t, f.x - 1.f, f.y - 1.f, f.w + 2.f, f.h + 2.f, LINE_MID, 1.f);
        const float c = 22.f;
        const sf::Color k = ui::CYAN;
        ui::fill(t, f.x - 3.f, f.y - 3.f, c, 3.f, k); ui::fill(t, f.x - 3.f, f.y - 3.f, 3.f, c, k);
        ui::fill(t, f.x + f.w + 3.f - c, f.y - 3.f, c, 3.f, k); ui::fill(t, f.x + f.w, f.y - 3.f, 3.f, c, k);
        ui::fill(t, f.x - 3.f, f.y + f.h, c, 3.f, k); ui::fill(t, f.x - 3.f, f.y + f.h + 3.f - c, 3.f, c, k);
        ui::fill(t, f.x + f.w + 3.f - c, f.y + f.h, c, 3.f, k); ui::fill(t, f.x + f.w, f.y + f.h + 3.f - c, 3.f, c, k);
        if (o < 0.999f) ui::fill(t, f.x, f.y - 1.f, f.w, 2.f, ui::alpha(ui::CYAN, 0.9f));   // the leading edge glows
    }

    void drawScreen() {
        sf::RenderTarget& t = T();
        // ---- the window's own ground: near-opaque panel + grid + slow scanline ----
        ui::fill(t, 0.f, 0.f, CW, CH, BG);   // solid: it hides the closed panels
        for (float gx = 0.f; gx < CW; gx += 48.f) ui::fill(t, gx, 0.f, 1.f, CH, GRID);
        for (float gy = 0.f; gy < CH; gy += 48.f) ui::fill(t, 0.f, gy, CW, 1.f, GRID);
        const float scan = std::fmod(m_time * 90.f, CH + 200.f) - 100.f;
        ui::fill(t, 0.f, scan, CW, 2.f, sf::Color(40, 245, 255, 10));

        drawShip();            cover({ 300.f, 120.f, 1000.f, 620.f }, rev(0.20f, 0.22f));
        drawHanging();
        drawRigs();
        drawLoad();            cover({ 430.f, 730.f, 840.f, 104.f }, rev(0.34f));
        drawCargo();           cover({ CARGO_X - 6.f, 840.f, 640.f, 170.f }, rev(0.36f));
        drawBelt();            cover({ BELT_X - 8.f, 860.f, 530.f, 100.f }, rev(0.40f));
        drawTopBar();          cover({ 0.f, 0.f, CW, 72.f }, rev(0.16f));
        drawStatusStrip();     cover({ 40.f, 88.f, 520.f, 110.f }, rev(0.24f));
        drawDrag();
        drawHolo();
        drawMenu();
        drawSplit();
        drawInfo();
    }

    // ========================================================================
    // DRAG, MENU, SPLIT, INFO
    // ========================================================================

    void drawDrag() {
        // snapping back after a drag that landed nowhere
        if (m_snapT > 0.f && m_snapLoc.valid()) {
            const R home = rectOf(m_snapLoc);
            const float k = 1.f - m_snapT / 0.18f;
            const sf::Vector2f p = m_snapFrom + (sf::Vector2f{ home.x + home.w * 0.5f, home.y + home.h * 0.5f } - m_snapFrom) * ease(k);
            if (const inv::Item* it = m_inv->at(m_snapLoc)) if (const inv::ItemDef* d = m_inv->def(*it))
                inv::Icons::get().draw(T(), d->icon, p.x - 28.f, p.y - 28.f, 56.f, 200);
        }
        if (!m_dragging) return;
        const inv::Item* it = m_inv->at(m_press);
        const inv::ItemDef* d = it ? m_inv->def(*it) : nullptr;
        if (!d) return;
        const sf::Vector2f p = m_dragPos;
        const R r{ p.x - 36.f, p.y - 36.f, 72.f, 72.f };
        ui::fill(T(), r.x + 6.f, r.y + 8.f, r.w, r.h, sf::Color(0, 0, 0, 120));   // a shadow: it's lifted
        itemSquare(r, *it, d, 0.76f);
        if (it->count > 1) txtR("x" + std::to_string(it->count), r.x + r.w - 4.f, r.y + r.h - 17.f, 11, ui::AMBER);
        // what dropping here would do
        const inv::Loc to = hit(mouse());
        if (to.valid() && to != m_press) {
            const bool ok = canDropHere(to);
            txt(ok ? "DROP TO PLACE" : "WON'T FIT HERE", r.x, r.y + r.h + 6.f, 11, ok ? GOOD : BAD);
        }
    }

    /// Screen rect of a location (for the snap-back).
    R rectOf(const inv::Loc& l) const {
        if (l.kind == inv::Loc::Cargo) return cargoRect(l.idx);
        if (l.kind == inv::Loc::Belt) return beltRect(l.idx);
        if (l.kind == inv::Loc::Fitted) {
            if (l.idx >= inv::FIT_RIG0) return rigIcon(l.idx - inv::FIT_RIG0);
            for (int h = 0; h < H_COUNT; ++h) {
                const int f = (h == H_PRIMARY) ? m_inv->primarySlot() : m_hang[h].fit;
                if (f == l.idx || (h == H_PRIMARY && (l.idx == inv::FIT_PRIMARY_A || l.idx == inv::FIT_PRIMARY_B)))
                    return { m_hang[h].box.x + 12.f, m_hang[h].box.y + 12.f, 56.f, 56.f };
            }
        }
        return { CW * 0.5f, CH * 0.5f, 1.f, 1.f };
    }

    void drawMenu() {
        if (!m_menuOpen) return;
        const R r = menuRect();
        const float a = holoFrame(r, m_menuT * 1.4f, ui::CYAN, true);   // 7.0: the same unfold as the card, a bit quicker
        if (a <= 0.f) return;
        m_fadeK = a;
        txtFit(nameAt(m_menuLoc), r.x + 14.f, r.y + 9.f, 13, ui::TEXT, r.w - 28.f);
        ui::fill(T(), r.x + 8.f, r.y + 32.f, r.w - 16.f, 1.f, fade(LINE_MID));
        const sf::Vector2f m = mouse();
        for (int i = 0; i < static_cast<int>(m_menuOpts.size()); ++i) {
            const R row = menuRow(i);
            const MenuOpt& o = m_menuOpts[i];
            const bool hot = row.has(m);
            if (hot && o.enabled) ui::fill(T(), row.x, row.y, row.w, row.h, o.act == A_DROP ? sf::Color(90, 20, 16) : sf::Color(12, 60, 70));
            const sf::Color c = !o.enabled ? DEAD : (o.act == A_DROP ? sf::Color(255, 110, 90)
                : o.act == A_SCRAP ? (hot ? ui::AMBER : MAT_T) : (hot ? ui::CYAN : ui::TEXT));
            txt(o.label, row.x + 12.f, row.y + 7.f, 13, c);
            if (!o.enabled) txtR(o.why, row.x + row.w - 10.f, row.y + 9.f, 10, DEAD);
        }
        m_fadeK = 1.f;
    }

    void drawSplit() {
        if (!m_splitOpen) return;
        const inv::Item* it = m_inv->at(m_splitLoc);
        const inv::ItemDef* d = it ? m_inv->def(*it) : nullptr;
        if (!d) return;
        ui::fill(T(), 0.f, 0.f, CW, CH, sf::Color(2, 3, 5, 150));
        const R r = splitRect();
        box(r, sf::Color(8, 12, 18, 252), ui::AMBER, 2.f);
        inv::Icons::get().draw(T(), d->icon, r.x + 20.f, r.y + 16.f, 48.f);
        txt("DIVIDE STACK", r.x + 80.f, r.y + 16.f, 16, ui::AMBER);
        txtFit(d->name, r.x + 80.f, r.y + 42.f, 12, DIM, r.w - 100.f);
        const int maxN = std::max(1, it->count - 1);
        const R tr = splitTrack();
        box(tr, CELL, LINE_MID);
        const float f = maxN > 1 ? static_cast<float>(m_splitN - 1) / (maxN - 1) : 0.5f;
        ui::fill(T(), tr.x, tr.y, tr.w * f, tr.h, ui::AMBER);
        const float hx = tr.x + tr.w * f;
        ui::fill(T(), hx - 7.f, tr.y - 9.f, 14.f, tr.h + 18.f, m_splitDrag ? ui::TEXT : ui::AMBER);
        char b[64];
        std::snprintf(b, sizeof b, "TAKE %d - LEAVE %d", m_splitN, it->count - m_splitN);
        txt(b, tr.x, tr.y + 24.f, 13, ui::TEXT);
        const sf::Vector2f m = mouse();
        auto btn = [&](const R& q, const std::string& s, sf::Color c) {
            const bool hot = q.has(m);
            box(q, hot ? ui::alpha(c, 0.25f) : PANEL, c);
            txt(s, q.x + (q.w - tw(s, 13)) * 0.5f, q.y + 8.f, 13, c);
        };
        btn(splitMinus(), "-", ui::TEXT); btn(splitPlus(), "+", ui::TEXT);
        btn(splitOk(), "SPLIT", GOOD); btn(splitCancel(), "CANCEL", DIM);
    }

    void drawInfo() {
        if (!m_infoOpen) return;
        const inv::Item* it = m_inv->at(m_infoLoc);
        inv::Item ghost;
        const inv::ItemDef* d = (it && !it->empty()) ? m_inv->def(*it) : nullptr;
        if (!d && m_infoLoc.kind == inv::Loc::Fitted) {
            const int e = m_inv->effectiveDef(m_infoLoc.idx);
            if (e >= 0) { ghost = inv::Item{ e, 255, 1 }; it = &ghost; d = m_inv->cat->get(e); }
        }
        if (!d) { m_infoOpen = false; return; }
        const float e = ease(m_infoT / 0.18f);
        ui::fill(T(), 0.f, 0.f, CW, CH, sf::Color(2, 3, 5, static_cast<std::uint8_t>(170 * e)));
        const R full = infoRect();
        const R r{ full.x, full.y + full.h * 0.5f * (1.f - e), full.w, full.h * e };
        const sf::Color edge = d->rakshari() ? sf::Color(210, 86, 43) : tierColor(*it, d);
        box(r, sf::Color(6, 9, 14, 252), edge, 2.f);
        if (e < 0.98f) return;

        // ---- left: the big icon ----
        const R ic{ r.x + 40.f, r.y + 40.f, 240.f, 240.f };
        itemSquare(ic, *it, d, 0.8f, stockView(*it, d));
        txt(tierName(*it, d), ic.x, ic.y + ic.h + 18.f, 14, tierText(*it, d));
        txt(std::string(d->origin) + " - " + inv::slotName(d->slot), ic.x, ic.y + ic.h + 42.f, 12, DIM);
        char lb[48]; std::snprintf(lb, sizeof lb, "LOAD %g", d->load);
        if (d->slot != inv::Slot::Consumable) txt(lb, ic.x, ic.y + ic.h + 64.f, 12, LABEL);
        else txt("CARRIED " + std::to_string(m_inv->countOf(it->def)), ic.x, ic.y + ic.h + 64.f, 12, LABEL);

        // ---- right: name, text, stats ----
        const float x = r.x + 320.f, w = r.w - 360.f;
        float y = r.y + 36.f;
        txtFit(d->name, x, y, 30, ui::TEXT, w - 50.f);
        y += 48.f;
        y = wrap(d->desc.empty() ? d->line : d->desc, x, y, w, 13, LABEL, 6) + 12.f;

        if (!d->specs.empty()) {
            txt("SPECS", x, y, 12, ui::CYAN); ui::fill(T(), x, y + 18.f, w, 1.f, LINE_LOW); y += 26.f;
            for (const auto& s : d->specs) { txt(s.first, x, y, 12, LABEL); txtR(s.second, x + 300.f, y, 12, ui::TEXT); y += 19.f; }
            y += 10.f;   // (the "fires as the stock gun" note went with 6.5)
        }
        const float colX = x + 400.f;   // compare column
        float yS = y;
        if (it->nRolls > 0) {
            txt("ROLLED STATS", x, y, 12, ui::CYAN); ui::fill(T(), x, y + 18.f, 400.f, 1.f, LINE_LOW); y += 26.f;
            for (int i = 0; i < it->nRolls; ++i) {
                const inv::Roll& ro = it->rolls[i];
                txt(inv::statInfo(ro.stat).name, x, y, 12, ro.bonus ? sf::Color(236, 196, 90) : LABEL);
                txtR(inv::fmtRoll(ro.stat, ro.value), x + 290.f, y, 12, ro.value < 0.f ? BAD : GOOD);
                // where in its range it rolled
                const float q = (ro.hi - ro.lo) > 0.001f ? std::clamp((ro.value - ro.lo) / (ro.hi - ro.lo), 0.f, 1.f) : 1.f;
                ui::fill(T(), x + 306.f, y + 6.f, 90.f, 6.f, CELL);
                ui::fill(T(), x + 306.f, y + 6.f, std::max(2.f, 90.f * q), 6.f, ro.bonus ? sf::Color(236, 196, 90) : ui::CYAN);
                y += 21.f;
            }
            txt("BAR = WHERE IT ROLLED IN ITS RANGE. GOLD = BONUS STAT", x, y + 2.f, 10, DEAD);
            y += 22.f;
        }
        else if (d->slot != inv::Slot::Consumable && !stockView(*it, d)) {
            txt("NO STATS - ITS EFFECT IS THE ITEM", x, y, 12, DIM); y += 22.f;
        }
        // ---- compared with what's fitted ----
        if (d->slot != inv::Slot::Consumable) {
            std::vector<Delta> deltas = compareFor(m_infoLoc);
            const float cx = (it->nRolls > 0) ? colX : x;
            float cy = (it->nRolls > 0) ? yS : y;
            const std::string head = m_infoLoc.kind == inv::Loc::Fitted ? "IF YOU TAKE IT OFF" : "IF YOU FIT IT";
            txt(head, cx, cy, 12, ui::AMBER); ui::fill(T(), cx, cy + 18.f, w - (cx - x), 1.f, sf::Color(74, 58, 0)); cy += 26.f;
            if (deltas.empty()) { txt("NO CHANGE", cx, cy, 12, DIM); cy += 20.f; }
            for (size_t i = 0; i < deltas.size() && i < 14; ++i) {
                const Delta& q = deltas[i];
                txtFit(q.name, cx, cy, 12, LABEL, 150.f);
                txtR(q.from, cx + 230.f, cy, 12, DIM);
                txt("->", cx + 238.f, cy, 12, DEAD);
                txtR(q.to, cx + 320.f, cy, 12, q.better ? GOOD : BAD);
                cy += 19.f;
            }
            (void)cy;
        }
        // close
        const R c = infoClose();
        box(c, c.has(mouse()) ? sf::Color(60, 20, 16) : PANEL, DIM);
        txt("X", c.x + 13.f, c.y + 8.f, 14, ui::TEXT);
        txt("[ESC] / [RMB] CLOSE", r.x + 40.f, r.y + r.h - 30.f, 11, DEAD);
    }

    /// Word-wrap upper-case text; returns the y after it.
    float wrap(const std::string& s, float x, float y, float w, unsigned size, sf::Color c, int maxLines, bool draw = true) {
        std::string cur, word;
        int lines = 0;
        for (size_t i = 0; i <= s.size(); ++i) {
            if (i == s.size() || s[i] == ' ') {
                const std::string test = cur.empty() ? word : cur + " " + word;
                if (tw(test, size) > w && !cur.empty()) {
                    if (lines < maxLines) { if (draw) txt(cur, x, y, size, c); y += size + 7.f; }
                    ++lines; cur = word;
                }
                else cur = test;
                word.clear();
            }
            else word += static_cast<char>(std::toupper(static_cast<unsigned char>(s[i])));
        }
        if (!cur.empty() && lines < maxLines) { if (draw) txt(cur, x, y, size, c); y += size + 7.f; }
        return y;
    }

    // ========================================================================
    // COMPARISON
    // ========================================================================

    struct Delta { std::string name, from, to; float rel; bool better; };

    /// What the frame gives, before any gear.
    inv::ShipBase frameBase() const {
        inv::ShipBase b;
        if (!m_em || !m_lua) return b;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) return b;
        const auto& ps = m_em->players[pi];
        const auto& hp = m_em->healths[pi];
        const bool refit = ps.kit.valid;
        const ship::ClassFeel feel = ship::classFeelFor(*m_lua, ps.kit);
        sol::state& L = *m_lua;
        b.hp = ps.baseMaxHp > 0.f ? ps.baseMaxHp : hp.maxHp;
        b.classDR = feel.damageReduction;
        // Live values carry the fitted gear (6.4): divide it back out.
        b.poise = ps.poiseMax / std::max(0.1f, ps.gear.poiseMul);
        b.energy = ps.baseMaxEnergy > 0.f ? ps.baseMaxEnergy : ps.maxEnergyDrive;
        b.regen = L["sprint_regen_speed"].get_or(20.f) * (refit ? ps.kit.regenScale * feel.regen : 1.f);
        b.turboPower = L["sprint_power_multiplier"].get_or(2.5f);
        b.turboDrain = L["sprint_drain_speed"].get_or(40.f);
        b.dashCost = feel.dashEnergyCost;
        b.heatCap = ps.maxWeaponHeat / std::max(0.1f, ps.gear.heatCapMul);
        b.cooling = L["weapon"]["heat_cool_rate"].get_or(34.f) * feel.heatCool;
        b.vent = L["weapon"]["heat_vent_rate"].get_or(50.f) * feel.heatVent;
        b.plasmaDmg = L["bullet_damage"].get_or(25.f);
        b.interval = L["fire_rate"].get_or(0.2f) * (refit ? ps.kit.fireIntervalScale : 1.f);
        b.boltSpeed = L["bullet_speed"].get_or(800.f);
        b.shotEnergy = L["weapon"]["shot_energy_cost"].get_or(6.f) * (refit ? ps.kit.shotEnergyScale : 1.f);
        b.riftDmg = L["rift_damage"].get_or(130.f) * (refit ? ps.kit.riftPower : 1.f);
        b.riftCharge = L["rift_charge_time"].get_or(0.5f);
        b.riftRadius = L["rift_burst_radius"].get_or(150.f);
        if (sol::optional<sol::table> wt = L["weapon"]) b.riftCooldown = (*wt)["rift_cooldown"].get_or(2.f);
        b.dashDist = feel.dashDistancePx; b.dashDur = feel.dashDuration; b.iframes = feel.dashIframes;
        b.parry = L["parry_window"].get_or(0.3f) * feel.parryWindow;
        b.turn = refit ? ps.kit.agilityScale : 1.f;
        b.magnet = L["scrap"]["magnet_radius"].get_or(150.f);
        b.capacity = capacityBase();
        b.cargo = static_cast<float>(m_inv->cargoBase);   // Cargo Racks add on top (6.7)
        b.barrels = refit ? ps.kit.primaryCount : 1;
        b.loadThrust = 1.f;
        return b;
    }

    /// The active Primary of a set of gear (6.5): its own numbers, its rarity,
    /// the frame's barrels. The stock Repeater keeps the plasma numbers.
    void weaponOf(const inv::Inventory& iv, inv::ShipBase& b) const {
        if (!iv.cat || !m_lua || !m_em) return;
        const int f = iv.primarySlot();
        const inv::ItemDef* d = iv.cat->get(iv.effectiveDef(f));
        if (!d) return;
        const inv::Item& it = iv.fit[f];
        const inv::TierK tk = it.empty() ? inv::TierK{} : iv.cat->tierK(it.tier, d);
        const float scale = tk.main, s2 = tk.sec;   // 6.8: damage / rate, speed, range
        b.plasmaDmg *= scale;
        b.interval /= s2;
        b.boltSpeed *= s2;
        b.range = b.boltSpeed * 1.5f;   // plasma: bullet_lifetime
        if (m_lua) b.range = b.boltSpeed * (*m_lua)["bullet_lifetime"].get_or(1.5f);
        if (d->stock) return;
        sol::optional<sol::table> items = (*m_lua)["items"];
        if (!items) return;
        sol::optional<sol::table> row = (*items)[d->key];
        if (!row) return;
        sol::optional<sol::table> wo = (*row)["weapon"];
        if (!wo) return;
        const sol::table& w = *wo;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        const bool refit = pi != (size_t)-1 && pi < m_em->players.size() && m_em->players[pi].kit.valid;
        const ship::KitProfile* kit = refit ? &m_em->players[pi].kit : nullptr;
        const std::string kind = w["kind"].get_or(std::string());
        if (kind == "flame" || kind == "beam") {
            b.heldPrimary = true;
            b.plasmaDmg = w["dps_max"].get_or(w["dps"].get_or(0.f)) * std::sqrt(static_cast<float>(std::max(1, b.barrels))) * scale;
            b.interval = w["tick"].get_or(0.1f);
            b.boltSpeed = 0.f;
            b.range = w["range"].get_or(400.f) * s2;
            b.shotEnergy = w["energy_per_s"].get_or(0.f);
            return;
        }
        float dmg = w["damage"].get_or(10.f);
        if (kind == "pellets") dmg *= w["pellets"].get_or(1);
        else if (kind == "seeker") dmg += w["blast_damage"].get_or(0.f);
        else if (kind == "needle") dmg += w["burst"].get_or(0.f);
        b.plasmaDmg = dmg * scale;
        b.interval = w["interval"].get_or(0.2f) * (kit ? kit->fireIntervalScale : 1.f) / s2;
        b.boltSpeed = kind == "chain" ? 0.f : w["speed"].get_or(800.f) * s2;
        b.range = kind == "chain" ? w["range"].get_or(400.f) * s2 : b.boltSpeed * w["life"].get_or(1.f);
        if (kind == "bullet" || kind == "pellets") b.range = 1e6f;   // 7.2: ballistic, endless
        b.shotEnergy = w["energy"].get_or(3.f) * (kit ? kit->shotEnergyScale : 1.f);
    }

    /// The fitted Heavy (6.6): damage, charge and blast radius of the gun
    /// itself. The stock Rift keeps its own numbers (rarity scales them).
    void heavyOf(const inv::Inventory& iv, inv::ShipBase& b) const {
        if (!iv.cat || !m_lua) return;
        const inv::ItemDef* d = iv.cat->get(iv.effectiveDef(inv::FIT_HEAVY));
        if (!d) return;
        const inv::Item& it = iv.fit[inv::FIT_HEAVY];
        const inv::TierK tk = it.empty() ? inv::TierK{} : iv.cat->tierK(it.tier, d);
        const float scale = tk.main, s2 = tk.sec;   // 6.8
        b.riftDmg *= scale;
        b.riftCharge /= s2;
        b.riftCooldown /= s2;
        if (d->stock) return;
        sol::optional<sol::table> items = (*m_lua)["items"];
        if (!items) return;
        sol::optional<sol::table> row = (*items)[d->key];
        if (!row) return;
        sol::optional<sol::table> wo = (*row)["weapon"];
        if (!wo) return;
        const sol::table& w = *wo;
        const std::string kind = w["kind"].get_or(std::string());
        float dmg = w["damage"].get_or(0.f);
        if (kind == "barb") dmg *= w["count"].get_or(3);
        b.riftDmg = dmg * scale;
        b.riftCharge = w["charge"].get_or(0.f) / s2;
        b.riftCooldown = w["cooldown"].get_or(1.f) / s2;
        b.riftRadius = kind == "limpet" ? w["blast_radius"].get_or(0.f) : 0.f;
    }

    /// The deflector a set of gear carries (its own numbers are the base).
    static void shieldOf(const inv::Inventory& iv, inv::ShipBase& b) {
        const inv::Item& d = iv.fit[inv::FIT_DEFLECTOR];
        b.hasShield = false; b.shieldCap = b.shieldRegen = b.shieldDelay = b.shieldBreak = 0.f;
        if (d.empty()) return;
        for (int i = 0; i < d.nRolls; ++i) {
            const inv::Roll& r = d.rolls[i];
            if (r.stat == inv::S_SHIELD_CAP) { b.hasShield = true; b.shieldCap = r.value; }
            if (r.stat == inv::S_SHIELD_REGEN) b.shieldRegen = r.value;
        }
    }

    std::vector<inv::StatLine> statsFor(const inv::Inventory& iv) const {
        inv::ShipBase b = frameBase();
        shieldOf(iv, b);
        weaponOf(iv, b);
        heavyOf(iv, b);
        inv::Totals t = iv.totals();
        t[inv::S_SHIELD_CAP] = 0.f; t[inv::S_SHIELD_REGEN] = 0.f;   // the deflector's own numbers are its base
        const float cap = b.capacity * (1.f + t[inv::S_LOAD_CAP] / 100.f);
        const inv::LoadBand band = inv::Inventory::bandFor(*m_lua, iv.load(), cap);
        b.loadThrust = band == inv::LoadBand::Overloaded ? (*m_lua)["inventory"]["overload_thrust"].get_or(0.5f) : 1.f;
        return inv::shipStats(b, t);
    }

    /// Row-by-row changes if the item at `l` were fitted (or taken off).
    std::vector<Delta> compareFor(const inv::Loc& l) const {
        std::vector<Delta> out;
        if (!l.valid() || !m_lua) return out;
        const inv::Item* it = const_cast<inv::Inventory*>(m_inv)->at(l);
        if (!it || it->empty()) return out;
        const inv::ItemDef* d = m_inv->def(*it);
        if (!d || d->slot == inv::Slot::Consumable) return out;
        inv::Inventory h = *m_inv;
        const inv::Loc to = h.quickFitTarget(l);
        if (!to.valid() || !h.move(l, to)) return out;
        const auto a = statsFor(*m_inv), b = statsFor(h);
        for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
            const float da = a[i].value, db = b[i].value;
            if (std::fabs(db - da) < 0.005f * std::max(1.f, std::fabs(da))) continue;
            Delta q;
            q.name = a[i].name;
            q.from = inv::fmtLine(a[i], da);
            q.to = inv::fmtLine(b[i], db);
            q.rel = std::fabs(db - da) / std::max(0.01f, std::fabs(da));
            q.better = (db > da) == a[i].higherBetter;
            out.push_back(q);
        }
        std::stable_sort(out.begin(), out.end(), [](const Delta& x, const Delta& y) { return x.rel > y.rel; });
        return out;
    }

    float capacityBase() const { return inv::Inventory::capacityFor(*m_lua, hullClass()); }

    // ========================================================================
    // STATE
    // ========================================================================

    EntityManager* m_em = nullptr;
    sol::state* m_lua = nullptr;
    sf::RenderWindow* m_window = nullptr;
    sf::Font* m_font = nullptr;
    uint32_t m_playerEntityId = 0;
    levelgen::LevelState* m_level = nullptr;
    zonearch::ZoneState* m_zone = nullptr;
    inv::Inventory* m_inv = nullptr;
    inv::RunLog* m_log = nullptr;
    const ship::ShipDesign* m_design = nullptr;
    const ship::Livery* m_livery = nullptr;
    const std::string* m_shipName = nullptr;
    UseFn  m_useFn;
    DropFn m_dropFn;

    tui::UI m_ui;
    tdraw::HullMesh m_mesh;
    std::vector<sf::Vertex> m_vscratch;
    float m_time = 0.f;

    // window
    sf::Vector2f m_mouse{};
    float m_animT = 0.f, m_closeT = 0.f;
    float m_shiftT = 0.f;          ///< -1..1: the window moved aside for a panel (7.0)
    inv::Loc m_hoverLoc;           ///< the holographic card's item (7.0)
    float m_hoverT = 0.f;
    float m_fadeK = 1.f;           ///< text fade while a holo frame opens
    bool  m_closing = false;
    float m_loadShown = 0.f;

    // picking and dragging
    uint32_t m_seed = 0;
    inv::Loc m_sel, m_press, m_clickLoc, m_snapLoc;
    bool  m_prevLeft = false, m_dragging = false;
    sf::Vector2f m_pressPos{}, m_dragPos{}, m_snapFrom{};
    float m_snapT = 0.f;
    bool  m_locked = false;
    std::string m_msg;
    bool  m_msgBad = false;
    float m_msgT = 0.f;

    // popups
    bool  m_menuOpen = false, m_splitOpen = false, m_infoOpen = false, m_splitDrag = false;
    inv::Loc m_menuLoc, m_splitLoc, m_infoLoc;
    std::vector<MenuOpt> m_menuOpts;
    sf::Vector2f m_menuPos{};
    float m_menuT = 0.f, m_infoT = 0.f;
    int   m_splitN = 1;

    // panels
    int   m_leftPage = 0;          ///< 0 STATS, 1 CRAFT, 2 ARMORY (dev)
    const DevState* m_devState = nullptr;
    bool m_dummyReq = false;     ///< ARMORY > TARGET DUMMIES (6.8b)
public:
    bool takeDummyRequest() { const bool r = m_dummyReq; m_dummyReq = false; return r; }
private:
    int   m_armTier = 2;           ///< the armory's rarity (0..4)
    // the fabricator
    int   m_fabDef = -1, m_fabLast = -1;
    float m_fabT = 0.f, m_fabTotal = 0.8f, m_fabFlash = 0.f;
    bool  m_leftOpen = false, m_rightOpen = false;
    float m_leftT = 0.f, m_rightT = 0.f;
    float m_runTime = 0.f;
    int   m_sector = 0;
};
