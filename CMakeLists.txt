
# ================================================================================
# Source code from @imguisource_bot
# Primary: t.me/ImGui_Source_FIXNEY (ImGui Source)
# Secondary: t.me/il2cpp_src (shit src 🧨)
# ================================================================================

cmake_minimum_required(VERSION 3.24)

project(velocity_linux LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)

pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)
pkg_check_modules(FREETYPE2 REQUIRED IMPORTED_TARGET freetype2)
pkg_check_modules(VULKAN REQUIRED IMPORTED_TARGET vulkan)
pkg_check_modules(LZ4 REQUIRED IMPORTED_TARGET liblz4)
pkg_check_modules(DBUS REQUIRED IMPORTED_TARGET dbus-1)
pkg_check_modules(LUAJIT REQUIRED IMPORTED_TARGET luajit)

set(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/velocity-cs2/project")

# ---------------------------------------------------------------------------
# Sources
# ---------------------------------------------------------------------------
set(VELOCITY_GAME_SOURCES
    "${PROJECT_ROOT}/core/features/misc/impl/agent_bone_probe.cpp"
    "${PROJECT_ROOT}/core/systems/impl/native_bullet_discovery.cpp"
    "${PROJECT_ROOT}/core/systems/impl/combat_bindings.cpp"
    "${PROJECT_ROOT}/core/systems/impl/command_protobuf.cpp"
    "${PROJECT_ROOT}/core/features/combat/impl/autostop.cpp"
    "${PROJECT_ROOT}/core/features/combat/impl/rage.cpp"
    "${PROJECT_ROOT}/core/features/combat/impl/legit.cpp"
    "${PROJECT_ROOT}/core/features/combat/impl/extrapolation.cpp"
    "${PROJECT_ROOT}/core/features/combat/impl/shared.cpp"
    "${PROJECT_ROOT}/core/systems/impl/hitboxes.cpp"
    "${PROJECT_ROOT}/core/systems/impl/player_discovery.cpp"
    "${PROJECT_ROOT}/core/systems/impl/player_snapshot.cpp"
    "${PROJECT_ROOT}/core/systems/impl/camera_discovery.cpp"
    "${PROJECT_ROOT}/core/systems/impl/round_context.cpp"
    "${PROJECT_ROOT}/core/systems/impl/command_discovery.cpp"
    "${PROJECT_ROOT}/core/systems/impl/entity_discovery.cpp"
    "${PROJECT_ROOT}/core/systems/impl/trace_discovery.cpp"
    "${PROJECT_ROOT}/core/systems/impl/weapon_data.cpp"
    "${PROJECT_ROOT}/core/systems/impl/input_angles.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/dlight.cpp"
    "${PROJECT_ROOT}/core/features/esp/player/player.glow.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/killfeed.cpp"
    "${PROJECT_ROOT}/core/systems/impl/materials.cpp"
    "${PROJECT_ROOT}/core/features/esp/player/player.chams.cpp"
    "${PROJECT_ROOT}/core/features/world/impl/weather.cpp"
    "${PROJECT_ROOT}/core/features/world/impl/world_material.cpp"
    "${PROJECT_ROOT}/core/features/world/impl/surface_effects.cpp"
    "${PROJECT_ROOT}/core/features/world/impl/exposure.cpp"
    "${PROJECT_ROOT}/core/features/world/impl/fog.cpp"
    "${PROJECT_ROOT}/core/systems/impl/particles.cpp"
    "${PROJECT_ROOT}/core/hooks/impl/utility.cpp"
    "${PROJECT_ROOT}/core/systems/impl/sound.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/impacts.cpp"
    "${PROJECT_ROOT}/utilities/logging/impl/console.cpp"
    "${PROJECT_ROOT}/utilities/debug_log.cpp"
    "${PROJECT_ROOT}/core/systems/impl/events.cpp"
    "${PROJECT_ROOT}/core/systems/lua/impl/lua_types.cpp"
    "${PROJECT_ROOT}/core/systems/lua/impl/lua_render.cpp"
    "${PROJECT_ROOT}/core/systems/lua/impl/lua_ui.cpp"
    "${PROJECT_ROOT}/core/systems/lua/impl/lua_modules.cpp"
    "${PROJECT_ROOT}/core/systems/lua/impl/lua_game.cpp"
    "${PROJECT_ROOT}/core/systems/lua/impl/lua_engine.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/other.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/airstrafe.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/fastladder.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/edgejump.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/edgestop.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/edgebug.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/jumpbug.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/pixel_surf.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/wall_tech.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/movement_feedback.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/movement_helper.cpp"
    "${PROJECT_ROOT}/core/features/movement/impl/bunnyhop.cpp"
    "${PROJECT_ROOT}/core/features/changer/impl/skinchanger.cpp"
    "${PROJECT_ROOT}/core/features/changer/impl/lobby.cpp"
    "${PROJECT_ROOT}/core/features/changer/impl/panorama_preview.cpp"
    "${PROJECT_ROOT}/core/features/changer/impl/custom_agent.cpp"
    "${PROJECT_ROOT}/core/systems/impl/prediction.cpp"
    "${PROJECT_ROOT}/core/systems/impl/visibility.cpp"
    "${PROJECT_ROOT}/core/systems/impl/view.cpp"
    "${PROJECT_ROOT}/core/systems/impl/tracing.cpp"
    "${PROJECT_ROOT}/core/systems/impl/commands.cpp"
    "${PROJECT_ROOT}/utilities/hooking/impl/relative_call.cpp"
    "${PROJECT_ROOT}/core/systems/impl/render_discovery.cpp"
    "${PROJECT_ROOT}/utilities/hooking/impl/instruction_byte.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/scope.cpp"
    "${PROJECT_ROOT}/core/systems/impl/convars.cpp"
    "${PROJECT_ROOT}/utilities/hooking/impl/dispatch.cpp"
    "${PROJECT_ROOT}/core/systems/impl/entities.cpp"
    "${PROJECT_ROOT}/core/systems/impl/interfaces.cpp"
    "${PROJECT_ROOT}/utilities/hooking/impl/vtable.cpp"
    "${PROJECT_ROOT}/core/systems/impl/schemas.cpp"
    "${PROJECT_ROOT}/utilities/memory/memory.cpp"
    "${PROJECT_ROOT}/utilities/math/math.cpp"
    "${PROJECT_ROOT}/utilities/proto/proto.cpp"
    "${PROJECT_ROOT}/utilities/random/random.cpp"
    "${PROJECT_ROOT}/utilities/utf8.cpp"
    "${PROJECT_ROOT}/utilities/threadpool/threadpool.cpp"
    "${PROJECT_ROOT}/utilities/steam/impl/http.cpp"
    "${PROJECT_ROOT}/utilities/steam/impl/friends.cpp"
    "${PROJECT_ROOT}/utilities/steam/impl/user.cpp"
    "${PROJECT_ROOT}/utilities/steam/impl/utils.cpp"
)

set(VELOCITY_GUI_SOURCES
    "${PROJECT_ROOT}/core/features/world/impl/scene.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/impacts.sound.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/impacts.render.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/kill_lightning.cpp"
    "${PROJECT_ROOT}/core/rendering/impl/menu/menu.core.cpp"
    "${PROJECT_ROOT}/core/rendering/impl/fonts.cpp"
    "${PROJECT_ROOT}/core/rendering/impl/menu/menu.config.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/hud.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/scoreboard_weapons.cpp"
    "${PROJECT_ROOT}/core/rendering/impl/menu/menu.player.cpp"
    "${PROJECT_ROOT}/core/rendering/impl/menu/menu.world.cpp"
    "${PROJECT_ROOT}/core/rendering/impl/menu/menu.misc.cpp"
    "${PROJECT_ROOT}/external/xdraw/xdraw.cpp"
    "${PROJECT_ROOT}/external/xdraw/xui/xui.cpp"
    "${PROJECT_ROOT}/external/xdraw/impl/vulkan_renderer.cpp"
    "${PROJECT_ROOT}/core/rendering/impl/context.cpp"
    "${PROJECT_ROOT}/core/rendering/impl/menu/menu.ragebot.cpp"
    "${PROJECT_ROOT}/core/rendering/impl/menu/menu.legitbot.cpp"
    "${PROJECT_ROOT}/external/imgui/imgui.cpp"
    "${PROJECT_ROOT}/external/imgui/imgui_draw.cpp"
    "${PROJECT_ROOT}/external/imgui/imgui_tables.cpp"
    "${PROJECT_ROOT}/external/imgui/imgui_widgets.cpp"
    "${PROJECT_ROOT}/external/imgui/backends/imgui_impl_vulkan.cpp"
    "${PROJECT_ROOT}/core/features/combat/impl/rage.render.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/camera.cpp"
    "${PROJECT_ROOT}/core/features/esp/other/other.prediction.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/viewmodel.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/flash_effect.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/fps_boost.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/removals.cpp"
    "${PROJECT_ROOT}/core/features/esp/projectile/inferno.overlay.cpp"
    "${PROJECT_ROOT}/core/features/esp/other/other.overlay.cpp"
    "${PROJECT_ROOT}/core/features/esp/impl/visuals.cpp"
    "${PROJECT_ROOT}/core/features/misc/impl/trajectory.cpp"
    "${PROJECT_ROOT}/core/features/esp/player/player.overlay.cpp"
    "${PROJECT_ROOT}/core/systems/impl/equipment_icons.cpp"
    "${PROJECT_ROOT}/core/systems/impl/animated_scene.cpp"
    "${PROJECT_ROOT}/core/systems/impl/model_preview.cpp"
    "${PROJECT_ROOT}/external/meshoptimizer/vertexcodec.cpp"
    "${PROJECT_ROOT}/external/meshoptimizer/indexcodec.cpp"
    "${PROJECT_ROOT}/external/xdraw/impl/glow.cpp"
    "${PROJECT_ROOT}/external/xdraw/impl/blur.cpp"
    "${PROJECT_ROOT}/external/xdraw/impl/post_process.cpp"
    "${PROJECT_ROOT}/core/features/changer/impl/econ_item_system.cpp"
    "${PROJECT_ROOT}/core/rendering/impl/menu/menu.skins.cpp"
)

set(VELOCITY_HOOK_SOURCES
    "${PROJECT_ROOT}/core/hooks/impl/vulkan.cpp"
    "${PROJECT_ROOT}/entry.cpp"
)

# ---------------------------------------------------------------------------
# Target definition
# ---------------------------------------------------------------------------
add_library(velocity SHARED
    ${VELOCITY_GUI_SOURCES}
    ${VELOCITY_GAME_SOURCES}
    ${VELOCITY_HOOK_SOURCES}
)

set_source_files_properties(
    "${PROJECT_ROOT}/external/imgui/backends/imgui_impl_vulkan.cpp"
    PROPERTIES COMPILE_DEFINITIONS "IMGUI_IMPL_VULKAN_NO_PROTOTYPES"
)

# Package the impact sounds in the library and reconfigure when a WAV changes.
set(IMPACT_AUDIO_HEADER "#pragma once\nnamespace impact_audio {\n")
foreach(clip IN ITEMS koch bratan thunder golda)
    set(wav "${PROJECT_ROOT}/core/resources/sounds/${clip}.wav")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${wav}")
    file(READ "${wav}" data HEX)
    string(REGEX REPLACE "(..)" "0x\\1," data "${data}")
    string(APPEND IMPACT_AUDIO_HEADER "inline constexpr unsigned char ${clip}[]{ ${data} };\n")
endforeach()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/impact_audio.hpp" CONTENT "${IMPACT_AUDIO_HEADER}}\n")

target_include_directories(velocity PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${PROJECT_ROOT}"
    "${PROJECT_ROOT}/external"
    "${PROJECT_ROOT}/external/vulkan/include"
    "${PROJECT_ROOT}/external/imgui"
    "${PROJECT_ROOT}/external/imgui/backends"
)

target_link_libraries(velocity PRIVATE
    PkgConfig::SDL3
    PkgConfig::FREETYPE2
    PkgConfig::VULKAN
    PkgConfig::LZ4
    PkgConfig::DBUS
    PkgConfig::LUAJIT
    ${CMAKE_DL_LIBS}
    Threads::Threads
)

# Steam Linux Runtime (sniper) does not ship libluajit-5.1.so.2; bundle it beside libvelocity.so
# and set RUNPATH to both $ORIGIN and the build output directory so preload copies also resolve it.
target_link_options(velocity PRIVATE
    "-Wl,-rpath,$ORIGIN:$<TARGET_FILE_DIR:velocity>"
)

find_library(LUAJIT_RUNTIME_LIB NAMES luajit-5.1 PATHS ${LUAJIT_LIBRARY_DIRS} /usr/lib /usr/lib64)
if(LUAJIT_RUNTIME_LIB)
    add_custom_command(TARGET velocity POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${LUAJIT_RUNTIME_LIB}"
            "$<TARGET_FILE_DIR:velocity>/libluajit-5.1.so.2"
        COMMENT "Copying libluajit-5.1.so.2 next to libvelocity.so for Steam Linux Runtime"
    )
endif()

set(EXPORTS_MAP "${PROJECT_ROOT}/core/hooks/exports.map")

set_target_properties(velocity PROPERTIES
    OUTPUT_NAME "velocity"
    PREFIX "lib"
    LINK_DEPENDS "${EXPORTS_MAP}"
    LIBRARY_OUTPUT_DIRECTORY_DEBUG      "${CMAKE_CURRENT_SOURCE_DIR}/bin/development"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE    "${CMAKE_CURRENT_SOURCE_DIR}/bin/release"
    LIBRARY_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_CURRENT_SOURCE_DIR}/bin/release"
    LIBRARY_OUTPUT_DIRECTORY            "${CMAKE_CURRENT_SOURCE_DIR}/bin/$<IF:$<CONFIG:Debug>,development,release>"
)

# ---------------------------------------------------------------------------
# Compile & Link flags
# ---------------------------------------------------------------------------
set(IS_DEV "$<CONFIG:Debug>")
set(IS_REL "$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>")
set(IS_CLANG "$<CXX_COMPILER_ID:Clang>")
set(IS_GCC "$<CXX_COMPILER_ID:GNU>")

target_compile_options(velocity PRIVATE
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    -ffunction-sections
    -fdata-sections
    -Wall
    -Wextra
    -Werror=format
    -Wno-deprecated-declarations
    -Wno-missing-field-initializers
    -Wno-unused-parameter
    -Wno-misleading-indentation
    $<${IS_CLANG}:-Wno-unknown-warning-option;-Wno-ignored-optimization-argument;-Wno-mismatched-tags;-Wno-constant-logical-operand>

    # Development (Debug)
    $<${IS_DEV}:-Og;-g1;-gz=zlib>

    # Release / MinSizeRel
    $<${IS_REL}:-DNDEBUG;-fno-ident;-fno-math-errno;-fno-trapping-math;-fmerge-all-constants>
    $<$<AND:${IS_REL},${IS_CLANG}>:-Oz;-flto>
    $<$<AND:${IS_REL},${IS_GCC}>:-Os;-flto=auto;-fno-semantic-interposition>
)

target_compile_definitions(velocity PRIVATE
    $<${IS_DEV}:DEV=1;VELOCITY_DEVELOPMENT=1>
)

target_link_options(velocity PRIVATE
    -Wl,--hash-style=both
    -Wl,--as-needed
    -Wl,--gc-sections
    -Wl,-Bsymbolic
    -Wl,-z,defs
    "-Wl,--version-script=${EXPORTS_MAP}"

    # Development (Debug)
    $<${IS_DEV}:-Wl,--compress-debug-sections=zlib>

    # Release / MinSizeRel
    $<$<AND:${IS_REL},${IS_CLANG}>:-fuse-ld=lld;-flto;-Wl,--icf=safe>
    $<$<AND:${IS_REL},${IS_GCC}>:-flto=auto>
    $<${IS_REL}:-Wl,-exclude-libs,ALL;-Wl,--strip-all;-Wl,--build-id=none;-Wl,-O2>
)

# Strip remaining metadata sections in release builds
find_program(STRIP_EXECUTABLE strip)
if(STRIP_EXECUTABLE AND CMAKE_BUILD_TYPE MATCHES "^(Release|MinSizeRel)$")
    add_custom_command(TARGET velocity POST_BUILD
        COMMAND "${STRIP_EXECUTABLE}" --strip-all -R .comment -R .note.gnu.property -R .note.gnu.build-id "$<TARGET_FILE:velocity>"
        COMMENT "Stripping release metadata sections"
        VERBATIM
    )
endif()
