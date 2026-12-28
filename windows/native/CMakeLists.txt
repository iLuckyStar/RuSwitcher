cmake_minimum_required(VERSION 3.24)
project(RuSwitcherNative LANGUAGES CXX)

set(RUSWITCHER_VERSION "1.2.2" CACHE STRING "Display version embedded in RuSwitcher.exe")
set(RUSWITCHER_VERSION_NUMERIC "1.2.2.0" CACHE STRING "Four-part numeric Windows version")

if(NOT RUSWITCHER_VERSION_NUMERIC MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "RUSWITCHER_VERSION_NUMERIC must contain four numeric components")
endif()

string(REPLACE "." "," RUSWITCHER_VERSION_COMMA "${RUSWITCHER_VERSION_NUMERIC}")
if(RUSWITCHER_VERSION MATCHES "-")
    set(RUSWITCHER_FILE_FLAGS "VS_FF_PRERELEASE")
else()
    set(RUSWITCHER_FILE_FLAGS "0x0L")
endif()
set(RUSWITCHER_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/assets/RuSwitcher.ico")
configure_file(src/resources.rc.in generated/resources.rc @ONLY)

add_executable(RuSwitcherNative WIN32
    src/main.cpp
    src/engine.cpp
    src/clipboard.cpp
    src/diagnostics.cpp
    src/dict.cpp
    src/freq_dict.cpp
    src/input_safety.cpp
    src/instant_switch.cpp
    src/settings.cpp
    src/settings_dialog.cpp
    src/text_fixes.cpp
    src/tray.cpp
    src/updater.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/generated/resources.rc
)

target_compile_features(RuSwitcherNative PRIVATE cxx_std_20)
target_compile_definitions(RuSwitcherNative PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX RUSWITCHER_VERSION_W=L\"${RUSWITCHER_VERSION}\")
target_link_libraries(RuSwitcherNative PRIVATE user32 gdi32 shell32 advapi32 ole32 comctl32 uiautomationcore wtsapi32 winhttp)

if(MSVC)
    target_compile_options(RuSwitcherNative PRIVATE /utf-8 /permissive- /W4
        $<$<CONFIG:Release>:/O1;/Os;/GL;/Gy;/Gw>)
    target_link_options(RuSwitcherNative PRIVATE
        $<$<CONFIG:Release>:/LTCG;/OPT:REF;/OPT:ICF;/INCREMENTAL:NO>)
endif()

set_target_properties(RuSwitcherNative PROPERTIES
    OUTPUT_NAME RuSwitcher
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

# Native Unit Tests
enable_testing()

add_executable(RuSwitcherNativeTests
    tests/test_main.cpp
    src/diagnostics.cpp
    src/settings.cpp
    src/clipboard.cpp
    src/dict.cpp
    src/freq_dict.cpp
    src/text_fixes.cpp
    src/input_safety.cpp
    src/updater.cpp
)
target_compile_features(RuSwitcherNativeTests PRIVATE cxx_std_20)
target_compile_definitions(RuSwitcherNativeTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(RuSwitcherNativeTests PRIVATE src)
target_link_libraries(RuSwitcherNativeTests PRIVATE user32 ole32 advapi32 uiautomationcore winhttp)
if(MSVC)
    target_compile_options(RuSwitcherNativeTests PRIVATE /utf-8 /permissive- /W4)
    set_target_properties(RuSwitcherNativeTests PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
endif()
add_test(NAME PureLogicTests COMMAND RuSwitcherNativeTests)

add_executable(RuSwitcherEngineTests
    tests/test_engine.cpp
    src/engine.cpp
    src/clipboard.cpp
    src/diagnostics.cpp
    src/dict.cpp
    src/freq_dict.cpp
    src/input_safety.cpp
    src/instant_switch.cpp
    src/settings.cpp
    src/text_fixes.cpp
)
target_compile_features(RuSwitcherEngineTests PRIVATE cxx_std_20)
target_compile_definitions(RuSwitcherEngineTests PRIVATE RUSWITCHER_TESTING UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(RuSwitcherEngineTests PRIVATE src)
target_link_libraries(RuSwitcherEngineTests PRIVATE user32 ole32 advapi32 uiautomationcore)
if(MSVC)
    target_compile_options(RuSwitcherEngineTests PRIVATE /utf-8 /permissive- /W4)
    set_target_properties(RuSwitcherEngineTests PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME EngineStateTests COMMAND RuSwitcherEngineTests)

# Instant detector tests (production 100% corpus tables)
add_executable(RuSwitcherInstantTests
    tests/test_instant.cpp
    src/instant_switch.cpp
    src/freq_dict.cpp
    src/text_fixes.cpp
    src/dict.cpp
    src/diagnostics.cpp
)
target_compile_features(RuSwitcherInstantTests PRIVATE cxx_std_20)
target_compile_definitions(RuSwitcherInstantTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(RuSwitcherInstantTests PRIVATE src)
target_link_libraries(RuSwitcherInstantTests PRIVATE user32 ole32)
if(MSVC)
    target_compile_options(RuSwitcherInstantTests PRIVATE /utf-8 /permissive- /W4)
    set_target_properties(RuSwitcherInstantTests PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME InstantDetectorTests COMMAND RuSwitcherInstantTests)

# Held-out generalization evaluator target (80% train only, evaluated against unseen 20% dev/test)
add_executable(RuSwitcherInstantHoldoutEval
    tests/test_instant.cpp
    src/instant_switch.cpp
    src/freq_dict.cpp
    src/text_fixes.cpp
    src/dict.cpp
    src/diagnostics.cpp
)
target_compile_features(RuSwitcherInstantHoldoutEval PRIVATE cxx_std_20)
target_compile_definitions(RuSwitcherInstantHoldoutEval PRIVATE RUSWITCHER_EVAL_HOLDOUT UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(RuSwitcherInstantHoldoutEval PRIVATE src)
target_link_libraries(RuSwitcherInstantHoldoutEval PRIVATE user32 ole32)
if(MSVC)
    target_compile_options(RuSwitcherInstantHoldoutEval PRIVATE /utf-8 /permissive- /W4)
    set_target_properties(RuSwitcherInstantHoldoutEval PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_executable(RuSwitcherClipboardTests
    tests/test_clipboard.cpp
)
target_compile_features(RuSwitcherClipboardTests PRIVATE cxx_std_20)
target_compile_definitions(RuSwitcherClipboardTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(RuSwitcherClipboardTests PRIVATE src)
target_link_libraries(RuSwitcherClipboardTests PRIVATE user32 gdi32)
if(MSVC)
    target_compile_options(RuSwitcherClipboardTests PRIVATE /utf-8 /permissive- /W4)
    set_target_properties(RuSwitcherClipboardTests PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME ClipboardTests COMMAND RuSwitcherClipboardTests)

add_executable(RuSwitcherInputPolicyTests
    tests/test_input_policy.cpp
    src/input_safety.cpp
)
target_compile_features(RuSwitcherInputPolicyTests PRIVATE cxx_std_20)
target_compile_definitions(RuSwitcherInputPolicyTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(RuSwitcherInputPolicyTests PRIVATE src)
target_link_libraries(RuSwitcherInputPolicyTests PRIVATE user32 ole32 uiautomationcore)
if(MSVC)
    target_compile_options(RuSwitcherInputPolicyTests PRIVATE /utf-8 /permissive- /W4)
    set_target_properties(RuSwitcherInputPolicyTests PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME InputPolicyTests COMMAND RuSwitcherInputPolicyTests)
