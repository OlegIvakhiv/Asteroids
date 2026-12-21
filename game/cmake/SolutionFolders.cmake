# Solution Explorer folders for Visual Studio.
#
# These folders are VIRTUAL: files stay exactly where they are on disk, so no
# #include changes. Each file is shown inside its real folder (Include/systems,
# Include/utils, scripts, ...) under the sub-folder named here.
#
# A file not listed below simply shows up in its real folder -- nothing
# breaks. CMake prints the names of such files when it configures; add them to
# a group here whenever you like.
#
# To regroup: move a file name to another vh_group(...) line, save, build.

macro(vh_group group)
    foreach(_vh_name ${ARGN})
        set("VH_GROUP_${_vh_name}" "${group}")
    endforeach()
endmacro()

# ---------------------------------------------------------------- systems ---
vh_group("Include/systems/Base"
    ISystem.hpp PhysicsSystem.hpp InputSystem.hpp CameraSystem.hpp)
vh_group("Include/systems/Combat"
    WeaponSystem.hpp ArmsSystem.hpp DamageSystem.hpp VentQTESystem.hpp
    TurretSystem.hpp)
vh_group("Include/systems/Enemies"
    AISystem.hpp EnemySystem.hpp BossSystem.hpp BountySystem.hpp)
vh_group("Include/systems/Player & Gear"
    InventorySystem.hpp GearFxSystem.hpp RepairSystem.hpp ShipAnimSystem.hpp
    CruiseSystem.hpp)
vh_group("Include/systems/World"
    ZoneSystem.hpp LevelSystem.hpp PoiSystem.hpp ScrapSystem.hpp
    LootSystem.hpp DebrisSystem.hpp)
vh_group("Include/systems/Rendering & FX"
    RenderSystem.hpp EffectsSystem.hpp ParticleSystem.hpp
    BackgroundSystem.hpp SpaceDustSystem.hpp)
vh_group("Include/systems/Audio"
    AudioSystem.hpp)
vh_group("Include/systems/UI & Screens"
    HudSystem.hpp MenuSystem.hpp RefitSystem.hpp InventoryScreen.hpp)
vh_group("Include/systems/Dev & Testing"
    DebugSystem.hpp DevSystem.hpp FiringRange.hpp TargetDummies.hpp)

# ------------------------------------------------------------------ utils ---
vh_group("Include/utils/Config & State"
    GameConfig.hpp GameState.hpp Settings.hpp LuaConfig.hpp InputRegistry.hpp
    DevState.hpp HunterRecord.hpp AppPath.hpp components.hpp)
vh_group("Include/utils/Ships"
    ShipDesign.hpp ShipFile.hpp ShipLivery.hpp ShipShatter.hpp ClassTuning.hpp)
vh_group("Include/utils/Items & Gear"
    Inventory.hpp ItemStats.hpp PlayerFx.hpp)
vh_group("Include/utils/Enemies & Combat"
    EnemyRanks.hpp Afterimage.hpp SeekTarget.hpp)
vh_group("Include/utils/World Gen"
    LevelGen.hpp FieldGen.hpp FieldGeom.hpp ZoneArchetypes.hpp)
vh_group("Include/utils/Models"
    FieldObjectModels.hpp PoiModels.hpp CitadelModel.hpp WreckDetail.hpp
    ScrapDetail.hpp TurretModel.hpp)
vh_group("Include/utils/Terminal UI"
    TerminalUI.hpp TermDraw.hpp UiPalette.hpp)
vh_group("Include/utils/Menu Feed & Doctrine"
    LiveFeed.hpp FeedSim.hpp ShadowWorld.hpp HunterPilot.hpp
    DoctrineStage.hpp DoctrineReels.hpp)

# ---------------------------------------------------------------- scripts ---
vh_group("scripts/Player & Items"
    player.lua items.lua)
vh_group("scripts/Enemies"
    enemy.lua rakshari_recruits.lua rakshari_veterans.lua)
vh_group("scripts/World"
    asteroids.lua zones.lua levels.lua pois.lua)
vh_group("scripts/Audio & Text"
    sounds.lua codex.lua)

# ------------------------------------------------------------------ apply ---
# vh_apply_solution_folders(<files...>): puts every file in its group, or in
# its real folder when it has none.
function(vh_apply_solution_folders)
    set(_unsorted "")
    foreach(_file ${ARGN})
        get_filename_component(_name "${_file}" NAME)
        file(RELATIVE_PATH _rel "${CMAKE_SOURCE_DIR}" "${_file}")
        get_filename_component(_dir "${_rel}" DIRECTORY)

        if (DEFINED "VH_GROUP_${_name}")
            set(_group "${VH_GROUP_${_name}}")
        else()
            set(_group "${_dir}")
            if (NOT _dir STREQUAL "src" AND NOT _dir STREQUAL "Include/core")
                list(APPEND _unsorted "${_name}")
            endif()
        endif()

        string(REPLACE "/" "\\" _group "${_group}")
        source_group("${_group}" FILES "${_file}")
    endforeach()

    if (_unsorted)
        list(JOIN _unsorted ", " _msg)
        message(STATUS "Solution folders: not in a group yet (shown in their real folder): ${_msg}")
    endif()
endfunction()
