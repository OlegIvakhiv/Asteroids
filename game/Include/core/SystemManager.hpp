#pragma once

#include <SFML/Graphics.hpp>
#include <sol/sol.hpp>
#include <box2d/box2d.h>
#include <vector>
#include <memory>

#include "EntityManager.hpp"
#include "EntityFactory.hpp"
#include "core/FractureImpl.hpp"
#include "utils/GameConfig.hpp"
#include "utils/InputRegistry.hpp"
#include "utils/GameState.hpp"
#include "utils/ShipDesign.hpp"
#include "utils/ShipFile.hpp"
#include "utils/DevState.hpp"
#include "utils/ZoneArchetypes.hpp"
#include "utils/LuaConfig.hpp"
#include "utils/HunterRecord.hpp"

// Include all system headers
#include "systems/ISystem.hpp"
#include "systems/InputSystem.hpp"
#include "systems/PhysicsSystem.hpp"
#include "systems/RenderSystem.hpp"
#include "systems/DamageSystem.hpp"
#include "systems/WeaponSystem.hpp"
#include "systems/AISystem.hpp"
#include "systems/EnemySystem.hpp"
#include "systems/ParticleSystem.hpp"
#include "systems/BackgroundSystem.hpp"
#include "systems/EffectsSystem.hpp"
#include "systems/DebugSystem.hpp"
#include "systems/ShipAnimSystem.hpp"
#include "systems/CameraSystem.hpp"
#include "systems/SpaceDustSystem.hpp"
#include "systems/HudSystem.hpp"
#include "systems/DebrisSystem.hpp"
#include "systems/ScrapSystem.hpp"          // scrap pickups + magnet
#include "systems/MenuSystem.hpp"
#include "systems/RefitSystem.hpp"
#include "systems/TurretSystem.hpp"          // turret AI
#include "systems/VentQTESystem.hpp"        // vent QTE and overdrive
#include "systems/DevSystem.hpp"            // tilde dev menu
#include "systems/ZoneSystem.hpp"           // zone visuals + background props
#include "systems/LevelSystem.hpp"          // generated levels: Void border, rift, map
#include "systems/CruiseSystem.hpp"         // exploration: CRUISE vs HUNT
#include "systems/RepairSystem.hpp"         // repair kits (Q)
#include "systems/PoiSystem.hpp"            // points of interest: guards, shields, beacons, charting
#include "systems/BountySystem.hpp"         // hunters sent after a killing spree
#include "systems/BossSystem.hpp"           // the Dreadnought: arena, attacks, death
#include "systems/InventorySystem.hpp"      // the equip screen (I), the belt (1-8), the Primary swap (Q)
#include "systems/LootSystem.hpp"           // gear drops in the world
#include "systems/ArmsSystem.hpp"           // the looted Primaries (6.5)
#include "systems/GearFxSystem.hpp"         // Named Rigs and faction gear (6.7)
#include "systems/TargetDummies.hpp"        // dev target dummies (6.8b)
#include "utils/Inventory.hpp"
#include "utils/LevelGen.hpp"
#include "utils/FieldGen.hpp"
#include <random>
#include "systems/AudioSystem.hpp"          // sound: sounds.lua, voices, watchers
#include <iostream>
#include <cmath>
#include <algorithm>

class SystemManager {
public:
    SystemManager(sf::RenderWindow& window, sol::state& lua)
        : m_window(window), m_lua(lua) {
    }

    ~SystemManager() {
        // Window closed mid-run: it still counts as a contract, abandoned.
        endRun(false);
        m_record.saveIfDirty();
        m_settings.saveIfDirty();          // closed with MACHINE RITES still open
        saveCurrentShip();                 // closed with the refit bay open
        if (b2World_IsValid(m_worldId)) {
            b2DestroyWorld(m_worldId);
        }
    }

    void init() {
        // 0. The terminal's memory and its codex text. Both optional: a
        //    missing record is a first launch, a missing codex.lua is a codex
        //    with names and no field notes.
        m_record.load();
        m_settings.load();                 // saves/settings.txt (MACHINE RITES); missing = defaults
        loadCodexScript();

        // 1. Box2D World
        b2WorldDef worldDef = b2DefaultWorldDef();
        worldDef.gravity = { 0.0f, 0.0f };
        m_worldId = b2CreateWorld(&worldDef);
        m_enemyRegistry.load(m_lua);

        // Zones are OPTIONAL, and are loaded here rather than in game.cpp so
        // there is ONE place that runs zones.lua. A failed load leaves
        // ZoneState::def() null and every consumer falls back to its pre-zone
        // behaviour, so an install without scripts/zones.lua still runs.
        reloadZones();
        loadLevels();                      // scripts/levels.lua; missing = unbounded space
        loadItems();                       // scripts/items.lua: the gear catalogue
        m_inventory.reset(m_itemCat, m_lua);
        m_entityManager.inv = &m_inventory;

        // 2. Create Player
        m_playerEntityId = m_entityFactory.createPlayer(
            m_entityManager, { 640.f, 360.f }, m_lua, m_worldId
        );

        // 3. Background stars
        m_entityManager.initBackground(m_window.getSize(), 800);

        // 3.5 Seed the shared world view
        m_gameView = m_window.getDefaultView();
        m_gameView.setCenter(m_entityManager.transforms[
            m_entityManager.getEntityIndex(m_playerEntityId)].position);

        // 4. InputRegistry (static, called once)
        InputRegistry::init();

        // 5. Prepare context
        const SystemContext ctx = makeContext();

        // 6. Init all systems (order doesn't matter here)
        m_inputSystem.init(ctx);
        m_physicsSystem.init(ctx);
        m_renderSystem.init(ctx);
        m_damageSystem.init(ctx);
        m_ventQTESystem.init(ctx);          // added
        m_weaponSystem.init(ctx);
        m_aiSystem.init(ctx);
        m_turretSystem.init(ctx);
        m_enemySystem.init(ctx);
        m_particleSystem.init(ctx);
        m_backgroundSystem.init(ctx);
        m_effectsSystem.init(ctx);
        m_debugSystem.init(ctx);
        m_cameraSystem.init(ctx);
        m_shipAnimSystem.init(ctx);
        m_spaceDustSystem.init(ctx);
        m_hudSystem.init(ctx);
        // 8192, not 2048: this capacity is load-bearing (see reserveAll's
        // docs -- systems hold references across entity creation, so a
        // reallocation would dangle them). Headroom is cheap; a heap
        // corruption in a busy fight is not.
        m_entityManager.reserveAll(8192);
        m_debrisSystem.init(ctx);
        m_scrapSystem.init(ctx);
        m_lootSystem.init(ctx);
        m_lootSystem.setRefs(&m_inventory);
        m_armsSystem.init(ctx);
        m_gearFxSystem.init(ctx);
        m_dummies.init(&m_entityManager, &m_window, m_playerEntityId,
            [this](const std::string& k, sf::Vector2f p) { return m_enemySystem.summon(k, p, false); });   // dev dummies
        m_armsSystem.setRefs(&m_inventory, &m_weaponSystem);
        m_lootSystem.clear();
        m_lootSystem.setSector(m_levelIndex);
        m_menuSystem.init(ctx);
        m_zoneSystem.init(ctx);
        m_devSystem.init(ctx);
        m_audioSystem.init(ctx);            // loads scripts/sounds.lua on the first call
        m_levelSystem.init(ctx);
        m_cruiseSystem.init(ctx);
        m_repairSystem.init(ctx);
        m_poiSystem.init(ctx);
        m_poiSystem.setEnemySystem(&m_enemySystem);
        m_bountySystem.init(ctx);
        m_bountySystem.setEnemySystem(&m_enemySystem);
        m_bossSystem.init(ctx);
        m_bossSystem.setEnemySystem(&m_enemySystem);
        m_inventorySystem.init(ctx);
        m_devSystem.setSystems(&m_enemySystem, &m_aiSystem, &m_debugSystem, &m_zoneSystem);
        loadCurrentShip();                 // the ship flown last time, model and paint included
        if (m_shipDesign.mountedGuns().empty() && m_shipDesign.mountedEngines().empty())
            m_shipDesign.autoMount();

        m_refitSystem.init(ctx);
        m_refitSystem.setDesign(&m_shipDesign);
        m_refitSystem.setLivery(&m_livery);
        m_refitSystem.setShipName(m_currentShipName);
        m_inventorySystem.setRefs(&m_inventory, &m_runLog, &m_shipDesign, &m_livery, &m_refitSystem.shipName(), &m_repairSystem);
        m_inventorySystem.setDrop([this](const inv::Item& it) { m_lootSystem.spawnFromShip(it); });
        m_inventorySystem.setDev(&m_dev);

        m_menuSystem.setRecord(&m_record);
        m_menuSystem.setSettings(&m_settings);
        m_hunterLosses = m_record.lost();
        m_menuSystem.setHunterLosses(m_hunterLosses);

        m_state = GameState::MainMenu;
    }

    void update(float realDt) {
        // Before anything draws. The starfield is rendered ahead of the
        // world-space pass, so regenerating it any later would leave one frame
        // of the old sky under the new zone -- the exact frame the player is
        // looking at when they switch.
        m_zoneSystem.applyIfDirty();

        m_menuSystem.setState(m_state, m_entityManager.scrap);
        m_menuSystem.setShip(&m_shipDesign, &m_livery, m_refitSystem.shipName());
        m_menuSystem.setRunSeconds(m_runTime);
        if (m_state == GameState::Playing && m_runActive) m_runTime += realDt;

        // ====================================================================
        // 1. MENU STATES (no game logic)
        // ====================================================================
        if (m_state == GameState::MainMenu || m_state == GameState::Tutorial) {
            m_menuSystem.update(realDt);
            // Mouse clicks on rows and buttons arrive through this channel
            const MenuAction clicked = m_menuSystem.takeClickAction();
            if (clicked != MenuAction::None) requestAction(clicked);
            return;
        }

        if (m_state == GameState::Refit) {
            m_refitSystem.update(realDt);
            if (m_refitSystem.wantsExit()) {
                m_refitSystem.clearExit();
                saveCurrentShip();          // what leaves the bay is what launches next time
                m_state = GameState::MainMenu;
                m_menuSystem.setState(m_state);   // this now calls primeInput()
            }
            return;
        }

        // ====================================================================
        // 1b. INVENTORY (the frozen world under the equip screen)
        // ====================================================================
        if (m_state == GameState::Inventory) {
            m_window.setView(m_cameraSystem.getWorldView());
            m_zoneSystem.update(0.f);
            m_levelSystem.drawWorld();
            m_debrisSystem.update(0.f);
            m_scrapSystem.draw();
            m_lootSystem.draw();
            m_particleSystem.update(0.f);
            m_renderSystem.update(0.f);
            m_inventorySystem.setFont(const_cast<sf::Font*>(m_hudSystem.font()));
            if (m_inventorySystem.updateScreen(realDt, m_runTime, m_levelIndex)) {
                m_state = GameState::Playing;
                m_menuSystem.setState(m_state);
            }
            if (m_inventorySystem.takeDummyRequest()) m_dummies.requestToggle();   // ARMORY > TARGET DUMMIES
            return;
        }

        // ====================================================================
        // 2. PAUSED (draw frozen world, show menu)
        // ====================================================================
        if (m_state == GameState::Paused) {
            m_window.setView(m_cameraSystem.getWorldView());
            m_zoneSystem.update(0.f);
            m_levelSystem.drawWorld();      // the Void and the rift stay on a held frame
            m_debrisSystem.update(0.f);     // wreckage stays on screen, frozen
            m_scrapSystem.draw();
            m_lootSystem.draw();
            m_particleSystem.update(0.f);
            m_renderSystem.update(0.f);
            m_debugSystem.update(0.f);

            // UI view – always matches current window size
            m_window.setView(sf::View(sf::FloatRect({ 0.f, 0.f },
                { static_cast<float>(m_window.getSize().x),
                  static_cast<float>(m_window.getSize().y) })));

            m_menuSystem.update(realDt);
            // Consume click actions for paused menu
            const MenuAction clicked = m_menuSystem.takeClickAction();
            if (clicked != MenuAction::None) requestAction(clicked);
            return;
        }

        // ====================================================================
        // 3. PLAYING / GAME OVER (run the simulation)
        // ====================================================================
        m_devSystem.frameBegin(realDt);

        // ----- 3a. LOGIC (scaled), under dev time control -----
        //
        // SPEED-UP RUNS MORE PASSES, NEVER A BIGGER STEP. PhysicsSystem steps
        // Box2D with the variable dt it is given, and that is only safe
        // because game.cpp clamps dt to 0.05s. Multiplying dt by 4 would hand
        // it 0.2s steps and bullets would tunnel through hulls. So 4x is four
        // ordinary passes; 1.5x is two passes of 0.75 frame each.
        //
        // DEV PAUSE SKIPS THE LOGIC BLOCK rather than passing dt = 0. Several
        // systems divide by dt or edge-detect input per call; zero-length
        // passes are an invitation to a NaN. Camera and rendering keep
        // running on real time, so free cam and overlays work while frozen.
        float dt = 0.f;
        if (m_dev.paused) {
            if (m_dev.stepFrames > 0) {
                --m_dev.stepFrames;
                dt = runLogicPass(1.f / 60.f);
            }
        }
        else {
            const float scale = std::clamp(m_dev.timeScale, 0.05f, 4.f);
            const int passes = std::max(1, static_cast<int>(std::ceil(scale - 0.001f)));
            const float passDt = std::min(realDt * scale / static_cast<float>(passes), dev::MAX_STEP);
            for (int k = 0; k < passes; ++k) dt += runLogicPass(passDt);
        }
        m_lastDt = dt;   // the target dummies book damage per game second

        // ----- 3a2. THE RIFT: the jump finished -- build the next level. Here,
        //      between the logic and the drawing, nothing is mid-iteration.
        if (m_levelState.wantNextLevel) {
            m_levelState.wantNextLevel = false;
            nextLevel();
        }

        // ----- 3b. CAMERA + SCREEN FX (real time) -----
        m_cameraSystem.update(realDt);
        m_entityManager.updateFx(realDt);

        // ----- 3c. STARS (screen space, inheriting shake + zoom) -----
        m_window.setView(m_cameraSystem.makeStarView(m_entityManager.starFieldSize));
        m_backgroundSystem.update(dt);

        // ----- 3d. WORLD SPACE -----
        m_window.setView(m_cameraSystem.getWorldView());
        m_zoneSystem.update(dt);      // backdrop: behind dust, debris and ships
        m_spaceDustSystem.update(dt);
        m_levelSystem.drawWorld();    // the Void and the rift: under everything that fights
        m_poiSystem.drawWorld();      // POI force shields
        m_bossSystem.drawUnder();     // bombardment markers, shotgun sectors, the pulse
        m_debrisSystem.update(dt);
        m_scrapSystem.draw();
        m_lootSystem.draw();          // gear on the ground
        m_particleSystem.update(dt);
        m_renderSystem.update(dt);
        m_armsSystem.draw();             // arc waves, lightning, the cutter beam, needles
        m_gearFxSystem.drawWorld();      // the Afterimage decoy, the RAM's glow
        m_dummies.setFont(m_hudSystem.font());
        m_dummies.drawWorld();           // dev: DPS under the target dummies
        m_inventorySystem.drawWorld();   // the drone worker, while it heals
        m_bossSystem.drawOver();      // reactor core, charge orbs, sight lines, death cracks
        m_debugSystem.update(dt);
        m_devSystem.drawWorld();

        // ----- 3e. SCREEN OVERLAY -----
        m_window.setView(sf::View(sf::FloatRect({ 0.f, 0.f },
            { static_cast<float>(m_window.getSize().x),
              static_cast<float>(m_window.getSize().y) })));

        m_renderSystem.drawScreenSpace();

        // ----- 3f. HUD -----
        m_hudSystem.update(realDt);
        m_levelSystem.setFont(m_hudSystem.font());
        m_poiSystem.setFont(m_hudSystem.font());
        m_bountySystem.setFont(m_hudSystem.font());
        m_bossSystem.setFont(m_hudSystem.font());
        m_bossSystem.drawHud({ static_cast<float>(m_window.getSize().x), static_cast<float>(m_window.getSize().y) });
        m_bountySystem.drawHud({ static_cast<float>(m_window.getSize().x), static_cast<float>(m_window.getSize().y) });
        m_poiSystem.drawHud({ static_cast<float>(m_window.getSize().x), static_cast<float>(m_window.getSize().y) });
        m_levelSystem.drawHud(realDt);      // minimap, full map (M), Void warnings, banners
        m_inventorySystem.setFont(const_cast<sf::Font*>(m_hudSystem.font()));
        if (m_levelState.active) m_inventorySystem.drawHud(realDt);   // the belt, the loadout, the load
        m_lootSystem.setFont(m_hudSystem.font());
        m_lootSystem.drawHud();                                         // the loot feed
        m_gearFxSystem.setFont(m_hudSystem.font());
        if (m_levelState.active) m_gearFxSystem.drawHud();             // rig readouts, Rage, Grudge, RAM
        if (m_state == GameState::Playing && m_runActive) m_runLog.sectorTime += realDt;

        // ----- 3f2. TUBE ON: the terminal switched the screen off on the way
        //      out; flight switches it back on. No-op once it has finished.
        m_menuSystem.overlay(realDt);

        // ----- 3g. GAME OVER OVERLAY -----
        if (m_state == GameState::GameOver) {
            m_menuSystem.update(realDt);
            // Routes now finish their close animation before acting, so the
            // action arrives here rather than from the keyboard path.
            const MenuAction clicked = m_menuSystem.takeClickAction();
            if (clicked != MenuAction::None) requestAction(clicked);
        }

        // ----- 3h. DEV MENU -- last, on top, and the only place dev actions
        //      run: every system has finished iterating by now, so creating
        //      and destroying entities here cannot pull a vector out from
        //      under anyone.
        m_devSystem.drawOverlay(realDt);
        serviceDevRequests();

        // ----- 3i. THE INVENTORY KEY. Last: this frame has been drawn, so the
        //      screen opens over a finished picture. InputRegistry is blocked
        //      while the dev menu is open, so it can't open under it.
        if (m_state == GameState::Playing) {
            const bool down = InputRegistry::isPressed(m_inventorySystem.openKey());
            const bool alive = m_entityManager.getEntityIndex(m_playerEntityId) != (size_t)-1;
            if (down && !m_invKeyWas && alive && m_levelState.active) openInventory();
            m_invKeyWas = down;
        }
        else m_invKeyWas = true;
    }

    /// The equip screen. The run pauses under it.
    void openInventory() {
        m_state = GameState::Inventory;
        m_menuSystem.setState(m_state);
        m_inventorySystem.open();
    }

    /// game.cpp forwards the wheel: in flight it swaps the Primary loadout.
    void onMouseWheel(float delta) {
        if (m_state == GameState::Playing) m_inventorySystem.onWheel(delta);
    }

    InventorySystem& getInventorySystem() { return m_inventorySystem; }
    inv::Inventory& getInventory() { return m_inventory; }

    /**
     * @brief Reload all three Lua scripts and rebuild the archetype cache.
     *
     * The one implementation behind F5 and the dev menu button. Without the
     * registry reload, enemy.lua edits silently do nothing.
     */
    bool reloadScripts() {
        // Invalidate every cached Lua table handle (luacfg::Table) and the
        // ClassFeel cache. Bumped BEFORE running the scripts on purpose: if a
        // script throws halfway, whatever globals it did replace are picked
        // up next frame -- the same as the old uncached reads behaved.
        luacfg::bumpEpoch();
        try {
            m_lua.script_file("scripts/player.lua");
            m_lua.script_file("scripts/asteroids.lua");
            m_lua.script_file("scripts/enemy.lua");
            m_enemyRegistry.load(m_lua);
            loadCodexScript();
            m_menuSystem.reloadText();

            // zones.lua is reloaded in the same breath, and the registry MUST
            // be rebuilt with it: every ZoneDef holds a sol::table into the old
            // Lua tables and re-running the script replaces those. Same
            // stale-handle trap the enemy registry has.
            reloadZones();
            loadLevels();                   // tuning only: the level in play keeps its shape
            {   // items.lua: the hold keeps its gear, re-found by key
                const inv::Catalogue old = m_itemCat;
                loadItems();
                m_inventory.cat = &m_itemCat;
                m_inventory.remap(old);
            }
            m_audioSystem.reload();         // sounds.lua: gains, caps, new files
            std::cout << "Scripts reloaded!" << std::endl;
            return true;
        }
        catch (const std::exception& e) {
            std::cerr << "Failed to reload Lua script: " << e.what() << std::endl;
            return false;
        }
    }

    /**
     * @brief Sound, once per frame, in every state. Called by game.cpp after
     *        update(): by then every system has raised this frame's sounds.
     */
    void updateAudio(float realDt) {
        using namespace settings;
        m_audioSystem.setUserVolumes(m_settings.get(MASTER), m_settings.get(EFFECTS), m_settings.get(TELLS),
            m_settings.get(AMBIENCE), m_settings.get(INTERFACE));
        m_audioSystem.frame(realDt, m_state);
    }

    // Accessors for main.cpp (if needed)
    EntityManager& getEntityManager() { return m_entityManager; }
    uint32_t getPlayerId() const { return m_playerEntityId; }
    DebugSystem& getDebugSystem() { return m_debugSystem; }
    HudSystem& getHudSystem() { return m_hudSystem; }
    GameState getState() const { return m_state; }
    MenuSystem& getMenuSystem() { return m_menuSystem; }
    RefitSystem& getRefitSystem() { return m_refitSystem; }
    DevSystem& getDevSystem() { return m_devSystem; }
    DevState& devState() { return m_dev; }
    ZoneSystem& getZoneSystem() { return m_zoneSystem; }
    const levelgen::LevelState& getLevelState() const { return m_levelState; }
    /// Dev/testing: rebuild the current run as sector `index` of `seed`.
    void devSetSector(uint32_t seed, int index) { m_runSeed = seed; m_levelIndex = std::max(0, index); restart(); }
    /// Dev/testing: the Lua state (tuning overrides from a test script).
    sol::state& devLua() { return m_lua; }
    /// Dev/testing: one unit of `key` at `pos`, awake, on its own.
    uint32_t devSummon(const std::string& key, sf::Vector2f pos) { return m_enemySystem.summon(key, pos, false); }
    uint32_t devRock(const std::string& key, sf::Vector2f pos) { return m_enemySystem.spawnAsteroid(key, pos, { 0.f, 0.f }); }
    TargetDummies& dummies() { return m_dummies; }
    const sf::View& worldView() { return m_cameraSystem.getWorldView(); }
    BossSystem& getBossSystem() { return m_bossSystem; }
    zonearch::ZoneState& getZoneState() { return m_zoneState; }
    const zonearch::ZoneRegistry& getZoneRegistry() const { return m_zoneRegistry; }

    /// What game.cpp clears the window to. Falls back to the original
    /// near-black when no zone is loaded.
    sf::Color voidColor() const {
        if (m_zoneState.blend.active) return m_zoneState.blend.voidColor;
        const zonearch::ZoneDef* z = m_zoneState.def();
        return z ? z->voidColor : sf::Color(2, 3, 5);
    }

    /**
     * @brief Load (or reload) zones.lua and rebuild the zone table.
     *
     * Kept separate from reloadScripts() so init() can call it once at startup,
     * where a missing file is a warning rather than a fatal error. Holds the
     * CURRENT zone by KEY across the reload: zone ids come from `zone_order`,
     * and an edit to that list would otherwise silently move you to a
     * different zone.
     */
    bool reloadZones() {
        const zonearch::ZoneDef* before = m_zoneState.def();
        const std::string key = before ? before->key : std::string();

        luacfg::bumpEpoch();   // see reloadScripts()
        try {
            m_lua.script_file("scripts/zones.lua");
        }
        catch (const std::exception& e) {
            std::cerr << "[SystemManager] scripts/zones.lua not loaded: "
                << e.what() << "\n  Running without zones.\n";
            return false;
        }

        m_zoneState.registry = &m_zoneRegistry;
        if (!m_zoneRegistry.load(m_lua)) return false;

        const uint8_t id = key.empty() ? m_zoneRegistry.defaultId()
            : m_zoneRegistry.idOf(key);
        m_zoneState.current = (id == zonearch::INVALID_ZONE)
            ? m_zoneRegistry.defaultId() : id;

        // Live props hold PropDef pointers into the registry just rebuilt.
        m_zoneState.dirty = true;
        return true;
    }

    /// Called by game.cpp when the menu confirms StartGame/RestartGame.
    void restart() {
        // 1. Free BodyUserData + clear all ECS vectors (does NOT touch Box2D)
        //    Sounds raised this frame survive it: the ENGAGE clamp that asked
        //    for this restart was raised a moment ago and has not played yet.
        std::vector<SoundEvent> pendingSounds = std::move(m_entityManager.sounds);
        m_entityManager.reset();
        m_entityManager.sounds = std::move(pendingSounds);

        // 2. Tear down and recreate the Box2D world
        if (b2World_IsValid(m_worldId)) {
            b2DestroyWorld(m_worldId);
        }
        b2WorldDef worldDef = b2DefaultWorldDef();
        worldDef.gravity = { 0.0f, 0.0f };
        m_worldId = b2CreateWorld(&worldDef);

        // 2.5 The level: generated before the player, who spawns at its start.
        sf::Vector2f spawn{ 640.f, 360.f };
        if (m_levelCfg.loaded) {
            levelgen::Level lv = levelgen::generate(m_levelCfg, m_levelIndex, m_runSeed);
            fieldgen::populate(lv, m_zoneRegistry, m_lua);   // fields, packs, streams, nav
            m_levelState.begin(m_levelCfg, std::move(lv));
            if (m_levelState.active) {
                spawn = m_levelState.level.start;
                m_zoneState.setByKey(m_levelState.level.cellZone[static_cast<size_t>(m_levelState.level.startCell)]);
            }
        }
        else m_levelState.end();

        // 3. Re-create the player
        m_playerEntityId = m_entityFactory.createPlayerFromDesign(
            m_entityManager, spawn, m_lua, m_worldId, m_shipDesign, m_livery);
        m_entityManager.inv = &m_inventory;   // kits and gear live in the inventory, across sectors

        m_gameView.setCenter(m_entityManager.transforms[
            m_entityManager.getEntityIndex(m_playerEntityId)].position);

        // 4. Re-point every system's context at the NEW worldId/playerEntityId
        //    (systems cached these by value in init(), so they're stale otherwise)
        //    Dev flags survive the restart; anything keyed by entity id does not,
        //    because ids restart at 1.
        m_dev.onRestart();
        const SystemContext ctx = makeContext();

        m_inputSystem.init(ctx);
        m_physicsSystem.init(ctx);
        m_renderSystem.init(ctx);
        m_damageSystem.init(ctx);
        m_ventQTESystem.init(ctx);          // added
        m_weaponSystem.init(ctx);
        m_aiSystem.init(ctx);
        m_turretSystem.init(ctx);
        m_enemySystem.init(ctx);
        m_particleSystem.init(ctx);
        m_backgroundSystem.init(ctx);
        m_effectsSystem.init(ctx);
        m_debugSystem.init(ctx);
        m_cameraSystem.init(ctx);
        m_shipAnimSystem.init(ctx);
        m_spaceDustSystem.init(ctx);
        m_hudSystem.init(ctx);
        m_debrisSystem.init(ctx);
        m_scrapSystem.init(ctx);
        m_lootSystem.init(ctx);
        m_lootSystem.setRefs(&m_inventory);
        m_armsSystem.init(ctx);
        m_gearFxSystem.init(ctx);
        m_dummies.init(&m_entityManager, &m_window, m_playerEntityId,
            [this](const std::string& k, sf::Vector2f p) { return m_enemySystem.summon(k, p, false); });   // dev dummies
        m_armsSystem.setRefs(&m_inventory, &m_weaponSystem);
        m_lootSystem.clear();
        m_lootSystem.setSector(m_levelIndex);
        m_menuSystem.init(ctx);
        m_zoneSystem.init(ctx);
        m_devSystem.init(ctx);
        m_audioSystem.init(ctx);            // new ids: forget every per-entity sound
        m_levelSystem.init(ctx);
        m_cruiseSystem.init(ctx);
        m_repairSystem.init(ctx);
        m_poiSystem.init(ctx);
        m_poiSystem.setEnemySystem(&m_enemySystem);
        m_bountySystem.init(ctx);
        m_bountySystem.setEnemySystem(&m_enemySystem);
        m_bossSystem.init(ctx);
        m_bossSystem.setEnemySystem(&m_enemySystem);
        m_inventorySystem.init(ctx);
        m_inventorySystem.setRefs(&m_inventory, &m_runLog, &m_shipDesign, &m_livery, &m_refitSystem.shipName(), &m_repairSystem);
        m_inventorySystem.setDrop([this](const inv::Item& it) { m_lootSystem.spawnFromShip(it); });
        m_inventorySystem.setDev(&m_dev);
        if (m_shipDesign.mountedGuns().empty() && m_shipDesign.mountedEngines().empty())
            m_shipDesign.autoMount();

        m_refitSystem.init(ctx);
        m_refitSystem.setDesign(&m_shipDesign);
        m_refitSystem.setLivery(&m_livery);

        m_state = GameState::Playing;
    }

    /// Central place all state transitions go through, so UI stays in sync.
    void requestAction(MenuAction action) {
        switch (action) {
        case MenuAction::StartGame:
        case MenuAction::RestartGame:
            endRun(false);              // PURGE AND RESTART abandons the live run
            // A new run: SECTOR 01 of a fresh seed.
            m_levelIndex = 0;
            m_runSeed = std::random_device{}();
            m_inventory.reset(m_itemCat, m_lua);   // gear lasts one run (for now)
            m_runLog.reset();
            restart();
            m_record.beginRun();
            m_runActive = true;
            m_runTime = 0.f;
            m_record.save();
            break;
        case MenuAction::ResumeGame:
            m_state = GameState::Playing;
            break;
        case MenuAction::QuitGame:
            endRun(false);
            m_record.saveIfDirty();
            m_window.close();
            break;
        case MenuAction::ShowTutorial:
            // Only record a real screen -- re-entering the tutorial from
            // itself must not make it its own return target.
            if (m_state != GameState::Tutorial)
                m_tutorialReturnTo = m_state;
            m_state = GameState::Tutorial;
            m_menuSystem.setState(m_state);
            break;
        case MenuAction::ShowRefit:
            m_state = GameState::Refit;
            m_menuSystem.setState(m_state);
            m_refitSystem.onEnter();
            break;
        case MenuAction::BackToMenu:
            // Closing the tutorial goes back where it came from. Every other
            // use of BackToMenu (ABANDON, RETURN AFTER DEATH) means the
            // terminal, and those are deliberate exits from the run.
            if (m_state == GameState::Tutorial) {
                m_state = m_tutorialReturnTo;
            }
            else {
                if (m_state == GameState::Paused) endRun(false);   // ABANDON
                m_state = GameState::MainMenu;
            }
            m_menuSystem.setState(m_state);
            break;
        default:
            break;
        }
    }

    void togglePause() {
        // A page opened from the pause screen (MACHINE RITES) takes ESC back
        // to HOLD first; only ESC on HOLD itself resumes the run.
        if (m_state == GameState::Paused && m_menuSystem.backOut()) return;
        if (m_state == GameState::Playing) m_state = GameState::Paused;
        else if (m_state == GameState::Paused) m_state = GameState::Playing;
    }

    void reloadEnemyRegistry() { m_enemyRegistry.load(m_lua); }

private:
    /// One place builds the context, so init() and restart() cannot drift --
    /// they had already been two hand-maintained copies of the same block.
    SystemContext makeContext() {
        SystemContext ctx;
        ctx.em = &m_entityManager;
        ctx.ef = &m_entityFactory;
        ctx.worldId = m_worldId;
        ctx.playerEntityId = m_playerEntityId;
        ctx.lua = &m_lua;
        ctx.window = &m_window;
        ctx.gameView = &m_gameView;
        ctx.enemyRegistry = &m_enemyRegistry;
        ctx.dev = &m_dev;
        ctx.zone = &m_zoneState;
        ctx.level = &m_levelState;
        return ctx;
    }

    /**
     * @brief One simulation pass: every logic system, bracketed by the dev
     *        cheat hooks, then the player-death check.
     * @param passDt Real-seconds share of this pass. Hitstop scales it.
     * @return The scaled dt this pass actually simulated.
     */
    /// Whisper Lattice (6.8b): while its slow is on, the ship moves the share of
    /// real time the slowed world step left out, so it flies at full speed.
    void whisperCatchUp(float passDt, float dt) {
        if (m_entityManager.whisperT <= 0.f || dt >= passDt - 1e-5f) return;
        const size_t pi = m_entityManager.getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_entityManager.physics.size()) return;
        // The dodge burst itself plays out in the slow (its distance is fixed);
        // the catch-up starts once it ends.
        if (pi < m_entityManager.players.size() && m_entityManager.players[pi].dashTimer > 0.f) return;
        const b2BodyId body = m_entityManager.physics[pi].bodyId;
        if (!b2Body_IsValid(body)) return;
        const b2Vec2 v = b2Body_GetLinearVelocity(body);
        const float extra = passDt - dt;
        b2Vec2 p = b2Body_GetPosition(body);
        p.x += v.x * extra;
        p.y += v.y * extra;
        b2Body_SetTransform(body, p, b2Body_GetRotation(body));
        m_entityManager.transforms[pi].position = { p.x * SCALE, p.y * SCALE };
    }

    float runLogicPass(float passDt) {
        const float dt = m_entityManager.advanceTime(passDt);

        m_devSystem.beginPass();

        m_cruiseSystem.update(dt);          // CRUISE/HUNT before turbo and weapons read it
        m_inventorySystem.update(dt);       // belt (1-8), Primary swap (Q), load band: before Repair and Input
        m_repairSystem.update(dt);          // repair kit: before InputSystem reads `repairing`
        m_inputSystem.update(dt);
        m_physicsSystem.update(dt);
        whisperCatchUp(passDt, dt);         // Whisper Lattice: the world slows, the ship does not
        m_shipAnimSystem.update(dt);
        m_effectsSystem.update(dt);
        m_physicsSystem.cleanup();
        m_enemySystem.update(dt);
        m_damageSystem.update(dt);
        m_ventQTESystem.update(dt);            // must set overdrive before weapon reads it
        m_weaponSystem.update(dt);
        m_armsSystem.update(dt);            // a looted Primary (plasma section stood down)
        m_gearFxSystem.update(dt);          // Named Rigs, Rage, Grudge, the RAM (6.7)
        m_aiSystem.update(dt);
        m_turretSystem.update(dt);
        m_bossSystem.update(dt);            // the Dreadnought (AISystem and TurretSystem skip it)
        m_scrapSystem.update(dt);           // after DamageSystem: this frame's drops exist
        m_lootSystem.update(dt);            // gear: rolls this frame's loot requests, pickups
        m_levelSystem.update(dt);           // sub-zone, the Void's edge, the rift
        m_poiSystem.update(dt);             // POIs: guards, shields, beacons, the 50% rule
        m_bountySystem.update(dt);          // a price on your head

        m_devSystem.endPass();

        // ---- CODEX: kills from this pass, sightings a few times a second ----
        for (const auto& k : m_entityManager.codexKills) {
            // 8.0: the codex knows the UNIT (any rank); the run record keeps the rank
            const enemyarch::ArchetypeDef* ka = m_enemyRegistry.byKey(k);
            const std::string ck = ka ? ka->baseKey : k;
            if (!ck.empty() && !m_record.seen(ck)) m_entityManager.sfxUi("term.codex.entry");
            m_record.kill(ck);
            logKill(k);
        }
        m_entityManager.codexKills.clear();
        m_seenScan -= passDt;
        if (m_seenScan <= 0.f) { m_seenScan = 0.25f; scanSightings(); }

        size_t playerIdx = m_entityManager.getEntityIndex(m_playerEntityId);
        // A hull at zero dies. Nothing used to do this: DamageSystem's death
        // pass skips the player on purpose (its loop frees enemies and rocks),
        // so a ship could sit at negative HP forever. Every damage source --
        // shots, rams, blasts, the Void -- ends up here.
        if (playerIdx != (size_t)-1 && !m_entityManager.godMode
            && m_entityManager.healths[playerIdx].currentHp <= 0.f) {
            killPlayer(playerIdx);
            playerIdx = (size_t)-1;
        }
        if (playerIdx == (size_t)-1 && m_state != GameState::GameOver) {
            // Edge-triggered: this block re-runs every pass while dead,
            // so anything stateful in here MUST check the transition.
            m_state = GameState::GameOver;
            endRun(true);
            m_hunterLosses = m_record.lost();
            m_menuSystem.setHunterLosses(m_hunterLosses);
        }
        return dt;
    }

    /// The hunter's ship comes apart: wreckage of its own hull, a blast, then
    /// the entity goes (which is what tips the run into GameOver, and what
    /// AudioSystem hears as the death).
    void killPlayer(size_t pi) {
        EntityManager& em = m_entityManager;
        const auto& tf = em.transforms[pi];
        const sf::Vector2f pos = tf.position;
        sf::Vector2f vel{ 0.f, 0.f };
        if (b2Body_IsValid(em.physics[pi].bodyId)) {
            const b2Vec2 v = b2Body_GetLinearVelocity(em.physics[pi].bodyId);
            vel = { v.x * SCALE, v.y * SCALE };
        }
        const auto rnd = [] { return static_cast<float>(rand()) / static_cast<float>(RAND_MAX); };
        const float rr = tf.rotation * 3.14159265f / 180.f, cs = std::cos(rr), sn = std::sin(rr);
        const sf::Color hull = m_livery.paint.hull;
        const sf::Color fill(static_cast<uint8_t>(hull.r * 0.45f), static_cast<uint8_t>(hull.g * 0.45f),
            static_cast<uint8_t>(hull.b * 0.45f), 235);
        for (const auto& pc : shatter::slice(m_shipDesign.renderOutline(), m_shipDesign.renderTriangles(), 3)) {
            const sf::Vector2f wc(pc.centre.x * cs - pc.centre.y * sn, pc.centre.x * sn + pc.centre.y * cs);
            const float L = std::max(0.5f, std::sqrt(wc.x * wc.x + wc.y * wc.y));
            WreckShard s;
            s.position = pos + wc;
            s.velocity = wc / L * (80.f + rnd() * 140.f) + vel * 0.6f;
            s.rotation = tf.rotation;
            s.angularVelocity = (rnd() < 0.5f ? -1.f : 1.f) * (90.f + rnd() * 200.f);
            s.lifetime = 2.6f + rnd() * 0.8f;
            s.fadeTime = 0.8f;
            s.drag = 0.45f;
            s.heat = 1.f;
            s.coolRate = 0.9f;
            s.radius = pc.radius;
            s.lineWidth = 1.6f;
            s.fill = fill;
            s.skinColor = m_livery.paint.outline;
            s.tris = pc.tris;
            s.skin = pc.skin;
            s.scar = pc.scar;
            em.wreckShards.push_back(std::move(s));
        }
        em.spawnExplosion(pos, sf::Color(255, 170, 70), 34, 2.4f);
        em.spawnShockRing(pos, 12.f, 230.f, 0.55f, m_livery.paint.plasma, 4.f, 320.f);
        em.addTrauma(0.9f);
        em.destroyEntity(pi);
    }

    /// Close the live run into the record, once. Death passes lost = true.
    void endRun(bool lost) {
        if (!m_runActive) return;
        m_runActive = false;
        m_record.endRun(m_runTime, lost, m_entityManager.scrap);
        m_record.save();
    }

    /// A sighting. The first one for a key opens its codex entry -- and says so.
    void catalogue(const std::string& key) {
        if (key.empty()) return;
        if (!m_record.seen(key)) m_entityManager.sfxUi("term.codex.entry");
        m_record.see(key);
    }

    /// Open codex entries for everything currently on screen. Dormant hulls
    /// are skipped: an ambush posing as a wreck must not show up in the
    /// bestiary before it wakes.
    void scanSightings() {
        const size_t pi = m_entityManager.getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1) return;
        const sf::Vector2f c = m_cameraSystem.getWorldView().getCenter();
        const sf::Vector2f half = m_cameraSystem.getWorldView().getSize() * 0.5f;
        for (size_t i = 0; i < m_entityManager.physics.size(); ++i) {
            if (i == pi || !b2Body_IsValid(m_entityManager.physics[i].bodyId)) continue;
            const sf::Vector2f d = m_entityManager.transforms[i].position - c;
            if (std::fabs(d.x) > half.x || std::fabs(d.y) > half.y) continue;
            const BodyUserData* ud = bodyUD(m_entityManager.physics[i].bodyId);
            if (!ud) continue;
            if (ud->type == BodyType::Enemy && i < m_entityManager.enemies.size()) {
                if (m_entityManager.enemies[i].dormant) continue;
                const auto* a = m_enemyRegistry.byId(m_entityManager.enemies[i].archetype);
                if (a) catalogue(a->baseKey);   // 8.0: one codex entry per unit
            }
            else if (ud->type == BodyType::Asteroid && m_entityManager.healths[i].codexKey[0]) {
                catalogue(m_entityManager.healths[i].codexKey);
            }
        }
    }

    /// scripts/codex.lua: field notes for the CODEX. Never fatal.
    void loadCodexScript() {
        try { m_lua.script_file("scripts/codex.lua"); }
        catch (const std::exception& e) {
            std::cerr << "[SystemManager] scripts/codex.lua not loaded: " << e.what()
                << "\n  The codex will show names without field notes.\n";
        }
    }

    void serviceDevRequests() {
        m_dummies.update(m_lastDt);       // end of frame: spawns, books damage, clears (dev)
        if (m_dev.requestReloadScripts) {
            m_dev.requestReloadScripts = false;
            m_devSystem.reportReload(reloadScripts());
        }
        if (m_dev.requestStockHold) {
            m_dev.requestStockHold = false;
            const int n = m_inventory.stockTest(m_lua);
            m_inventorySystem.hudMessage(n > 0 ? "TEST GEAR IN THE HOLD - PRESS I" : "THE HOLD IS FULL", 2.5f);
        }
        if (m_dev.requestOpenArmory) {
            m_dev.requestOpenArmory = false;
            const bool alive = m_entityManager.getEntityIndex(m_playerEntityId) != (size_t)-1;
            if (m_state == GameState::Playing && alive && m_levelState.active) {
                openInventory();
                m_inventorySystem.showArmory();
            }
            else m_inventorySystem.hudMessage("THE ARMORY OPENS IN A RUN", 2.f);
        }
    }

public:

    const enemyarch::EnemyRegistry& getEnemyRegistry() const { return m_enemyRegistry; }

private:
    sf::RenderWindow& m_window;
    sf::View m_gameView;
    sol::state& m_lua;
    enemyarch::EnemyRegistry m_enemyRegistry;

    b2WorldId m_worldId;
    EntityManager m_entityManager;
    EntityFactory m_entityFactory;
    uint32_t m_playerEntityId = 0;
    GameState m_state = GameState::MainMenu;

    /// Where ShowTutorial was requested from, so closing it returns there
    /// instead of dumping the player out of a live run.
    GameState m_tutorialReturnTo = GameState::MainMenu;

    int m_hunterLosses = 0;

    // ---- The terminal's memory (saves/hunter_record.txt) ----
    record::HunterRecord m_record;
    bool  m_runActive = false;   ///< a contract is in progress and not yet recorded
    float m_runTime = 0.f;       ///< seconds in the field, real time while Playing
    float m_seenScan = 0.f;

    ship::ShipDesign m_shipDesign = ship::ShipDesign::stock();
    ship::Livery     m_livery;   ///< Paint, decals, cockpit. Persists across runs.
    RefitSystem m_refitSystem;

    // ---- All systems (default-constructible) ----
    InputSystem m_inputSystem;
    PhysicsSystem m_physicsSystem;
    RenderSystem m_renderSystem;
    DamageSystem m_damageSystem;
    VentQTESystem m_ventQTESystem;           // added
    WeaponSystem m_weaponSystem;
    AISystem m_aiSystem;
    TurretSystem m_turretSystem;
    EnemySystem m_enemySystem;
    ParticleSystem m_particleSystem;
    BackgroundSystem m_backgroundSystem;
    EffectsSystem m_effectsSystem;
    DebugSystem m_debugSystem;
    ShipAnimSystem  m_shipAnimSystem;
    CameraSystem    m_cameraSystem;
    SpaceDustSystem m_spaceDustSystem;
    HudSystem m_hudSystem;
    DebrisSystem m_debrisSystem;
    ScrapSystem  m_scrapSystem;
    LootSystem   m_lootSystem;
    ArmsSystem   m_armsSystem;
    GearFxSystem m_gearFxSystem;
    TargetDummies m_dummies;         ///< dev (6.8b)
    float        m_lastDt = 0.f;
    MenuSystem m_menuSystem;
    AudioSystem m_audioSystem;
    settings::Settings m_settings;    ///< MACHINE RITES: saves/settings.txt
    std::string m_currentShipName;    ///< Hangar name of the ship restored at launch ("" = never named)

    // ---- The active ship, across launches ----
    // The design lives on this class and used to start as ShipDesign::stock()
    // every launch: the medium preset, no model, default paint -- whatever was
    // built in the refit bay last session was gone. Now the ship that leaves
    // the bay is written to saves/current_ship.lua (same format as ships/,
    // so the same validating loader reads it) and comes back at launch.
    static std::filesystem::path currentShipPath() { return std::filesystem::path("saves") / "current_ship.lua"; }

    void loadCurrentShip() {
        std::error_code ec;
        if (!std::filesystem::exists(currentShipPath(), ec)) return;   // first launch: stock ship
        ship::ShipDesign d;
        ship::Livery lv;
        std::string name, err;
        if (!ship::shipfile::load(currentShipPath().string(), d, lv, name, err)) return;   // bad file: stock ship
        m_shipDesign = d;
        m_livery = lv;
        ship::migrateLivery(m_livery, m_shipDesign.envelope());
        m_currentShipName = (name == "UNNAMED") ? std::string() : name;
    }

    void saveCurrentShip() {
        std::error_code ec;
        std::filesystem::create_directories(currentShipPath().parent_path(), ec);
        const std::string& n = m_refitSystem.shipName();
        std::string err;
        ship::shipfile::writeFile(currentShipPath(), m_shipDesign, m_livery, n.empty() ? "UNNAMED" : n, err);
    }
    // ---- Zones ----
    zonearch::ZoneRegistry m_zoneRegistry;
    zonearch::ZoneState    m_zoneState;   ///< Survives restarts, like DevState
    ZoneSystem             m_zoneSystem;
    LevelSystem            m_levelSystem;
    CruiseSystem           m_cruiseSystem;
    RepairSystem           m_repairSystem;
    PoiSystem              m_poiSystem;
    BountySystem           m_bountySystem;
    BossSystem             m_bossSystem;

    // ---- Inventory (scripts/items.lua) ----
    // The catalogue, the run's gear and the run's record. A new run resets
    // the gear and the log; a rift to the next sector keeps both.
    inv::Catalogue  m_itemCat;
    inv::Inventory  m_inventory;
    inv::RunLog     m_runLog;
    InventorySystem m_inventorySystem;
    bool            m_invKeyWas = true;

    void loadItems() {
        try { m_lua.script_file("scripts/items.lua"); }
        catch (const std::exception& e) {
            std::cerr << "[SystemManager] scripts/items.lua not loaded: " << e.what() << "\n  No gear this run.\n";
            return;
        }
        m_itemCat.load(m_lua);
    }

    /// One kill into the RUN RECORD. Non-enemy keys are field objects.
    void logKill(const std::string& k) {
        const enemyarch::ArchetypeDef* a = m_enemyRegistry.byKey(k);
        if (!a) { ++m_runLog.objects; return; }
        ++m_runLog.total;
        std::string name = a->display.empty() ? a->key : a->display;
        for (auto& ch : name) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        ++m_runLog.kills[name];
        m_runLog.killColor[name] = a->color;
        sol::optional<sol::table> bossT = a->config["boss"];
        const bool mainBoss = a->config["boss_rank"].get_or(std::string()) == "boss";
        const bool elite = a->config["squad_role"].get_or(std::string()) == "elite" || a->plateEdgeWidth > 0.f;
        if (mainBoss) ++m_runLog.bosses;
        else if (bossT) ++m_runLog.miniBosses;
        else if (elite) ++m_runLog.elites;
        const float hp = a->config["hp"].get_or(0.f);
        if (hp > m_runLog.strongestHp) {
            m_runLog.strongestHp = hp;
            m_runLog.strongest = name;
            m_runLog.strongestKind = mainBoss ? "BOSS" : (bossT ? "MINI-BOSS" : (elite ? "ELITE" : ""));
            m_runLog.strongestSector = m_levelIndex;
        }
    }

    // ---- Generated levels (scripts/levels.lua) ----
    // The first piece of run state: which sector of the run this is, and the
    // run's seed. The rift moves to the next index; a new run resets both.
    levelgen::Config     m_levelCfg;
    levelgen::LevelState m_levelState;
    int      m_levelIndex = 0;
    uint32_t m_runSeed = 0;

    void loadLevels() {
        // Points of interest: optional. Without it, levels have no POIs.
        try { m_lua.script_file("scripts/pois.lua"); }
        catch (const std::exception& e) {
            std::cerr << "[SystemManager] scripts/pois.lua not loaded: " << e.what() << "\n  Levels will have no POIs.\n";
        }
        try { m_lua.script_file("scripts/levels.lua"); }
        catch (const std::exception& e) {
            std::cerr << "[SystemManager] scripts/levels.lua not loaded: " << e.what()
                << "\n  Running in unbounded space.\n";
            m_levelCfg.loaded = false;
            return;
        }
        m_levelCfg.load(m_lua);
    }

    /**
     * @brief Through the rift: the next sector, same run, same ship.
     *
     * Rebuilds the world exactly as a restart does -- a clean Box2D world and
     * fresh systems -- but carries what is ABOARD: hull, energy, heat and the
     * scrap this run has collected. The run stays open in the Hunter Record.
     */
    void nextLevel() {
        struct Carry { bool ok = false; float hp = 0, maxHp = 0, energy = 0, heat = 0, bounty = 0, corruption = 0; int scrap = 0, kills = 0, picked = 0; } c;
        const size_t pi = m_entityManager.getEntityIndex(m_playerEntityId);
        if (pi != (size_t)-1) {
            c.ok = true;
            c.hp = m_entityManager.healths[pi].currentHp;
            c.maxHp = m_entityManager.healths[pi].maxHp;
            c.energy = m_entityManager.players[pi].energyDrive;
            c.heat = m_entityManager.players[pi].weaponHeat;
            c.corruption = m_entityManager.players[pi].corruption;   // the Void stays in the pilot (6.8b)
            c.kills = m_entityManager.runKills; c.picked = m_entityManager.runScrap; c.bounty = m_entityManager.bountyHeat;
        }
        c.scrap = m_entityManager.scrap;
        ++m_levelIndex;
        m_runLog.sectorTime = 0.f;           // the gear itself is in m_inventory: it just carries
        restart();
        m_entityManager.scrap = c.scrap;
        {
            const size_t ci = m_entityManager.getEntityIndex(m_playerEntityId);
            if (c.ok && ci != (size_t)-1) m_entityManager.players[ci].corruption = c.corruption;
        }
        m_inventorySystem.applyGearNow();   // gear max hull / energy first, then what's aboard
        const size_t ni = m_entityManager.getEntityIndex(m_playerEntityId);
        if (c.ok && ni != (size_t)-1) {
            m_entityManager.healths[ni].currentHp = std::min(c.hp, m_entityManager.healths[ni].maxHp);
            m_entityManager.players[ni].energyDrive = std::min(c.energy, m_entityManager.players[ni].maxEnergyDrive);
            m_entityManager.players[ni].weaponHeat = c.heat;
            m_entityManager.runKills = c.kills; m_entityManager.runScrap = c.picked; m_entityManager.bountyHeat = c.bounty;
        }
    }

    // ---- Dev ----
    DevState  m_dev;         ///< Declared before DevSystem only for readability; no ctor dependency.
    DevSystem m_devSystem;
};