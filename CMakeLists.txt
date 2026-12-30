cmake_minimum_required(VERSION 3.20)
project(qmmp_atarist VERSION 0.1.6 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ATARI_BUILD_PLUGIN "Build the Qmmp input module" ON)
find_package(Threads REQUIRED)
set(ENGINE "${CMAKE_CURRENT_SOURCE_DIR}/vendor/AtariAudio/src")
add_library(atari_engine STATIC
    ${ENGINE}/external/ice_24.cpp
    ${ENGINE}/external/lzh.cpp
    ${ENGINE}/external/Musashi/m68k.cpp
    ${ENGINE}/external/Musashi/m68kcpu.cpp
    ${ENGINE}/external/Musashi/m68kops.cpp
    ${ENGINE}/AtariAudioRenderer.cpp
    ${ENGINE}/AtariMachine.cpp
    ${ENGINE}/Blitter.cpp
    ${ENGINE}/Mk68901.cpp
    ${ENGINE}/SndhRenderer.cpp
    ${ENGINE}/SteDac.cpp
    ${ENGINE}/timedb.cpp
    ${ENGINE}/ym2149c.cpp
    ${ENGINE}/YmRenderer.cpp
)
target_include_directories(atari_engine PUBLIC "${ENGINE}")
if(WIN32)
    set(PCM_PROCESS src/pcm-process-win.cpp)
else()
    set(PCM_PROCESS src/pcm-process.cpp)
endif()
add_executable(qmmp-atari-helper src/atari-helper.cpp src/loop-detector.cpp)
target_link_libraries(qmmp-atari-helper PRIVATE atari_engine)
if(WIN32)
    if(NOT MINGW)
        message(FATAL_ERROR "The Windows build targets Qmmp's MinGW ABI")
    endif()
    target_link_options(qmmp-atari-helper PRIVATE -municode)
endif()

if(ATARI_BUILD_PLUGIN)
    find_package(Qt6 REQUIRED COMPONENTS Core Widgets)
    set(QMMP_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/vendor/qmmp-2.3.3/include"
        CACHE PATH "Directory containing the matching qmmp/ API headers")
    if(NOT EXISTS "${QMMP_INCLUDE_DIR}/qmmp/decoderfactory.h")
        message(FATAL_ERROR "Set QMMP_INCLUDE_DIR to the matching Qmmp API headers")
    endif()
    if(NOT QMMP_LIBRARY OR NOT EXISTS "${QMMP_LIBRARY}")
        message(FATAL_ERROR "Set QMMP_LIBRARY to the installed Qmmp library")
    endif()
    add_library(atari MODULE
        src/atari-factory.cpp src/atari-factory.h
        src/atari-metadata.cpp src/atari-metadata.h
        ${PCM_PROCESS} src/pcm-process.h
    )
    set_target_properties(atari PROPERTIES AUTOMOC ON OUTPUT_NAME atariaudio)
    if(WIN32)
        set_target_properties(atari PROPERTIES PREFIX "")
    endif()
    target_include_directories(atari PRIVATE "${QMMP_INCLUDE_DIR}")
    target_compile_definitions(atari PRIVATE ATARI_PLUGIN_VERSION="${PROJECT_VERSION}")
    target_link_libraries(atari PRIVATE Qt6::Core Qt6::Widgets Threads::Threads "${QMMP_LIBRARY}")
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME atari-renderer COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/renderer-test.py" "$<TARGET_FILE:qmmp-atari-helper>")
    add_executable(pcm-cache-test tests/pcm-cache-test.cpp ${PCM_PROCESS})
    target_include_directories(pcm-cache-test PRIVATE src)
    target_link_libraries(pcm-cache-test PRIVATE Threads::Threads)
    add_test(NAME pcm-cache COMMAND pcm-cache-test)
    if(ATARI_BUILD_PLUGIN)
        add_executable(album-metadata-test tests/album-metadata-test.cpp src/atari-metadata.cpp)
        target_include_directories(album-metadata-test PRIVATE src "${QMMP_INCLUDE_DIR}")
        target_link_libraries(album-metadata-test PRIVATE Qt6::Core)
        add_test(NAME album-metadata COMMAND album-metadata-test "$<TARGET_FILE:qmmp-atari-helper>")
        add_executable(plugin-smoke-test tests/plugin-smoke-test.cpp)
        target_include_directories(plugin-smoke-test PRIVATE "${QMMP_INCLUDE_DIR}")
        target_link_libraries(plugin-smoke-test PRIVATE Qt6::Core Qt6::Widgets "${QMMP_LIBRARY}")
        add_dependencies(plugin-smoke-test atari qmmp-atari-helper)
        add_test(NAME plugin-smoke COMMAND plugin-smoke-test "$<TARGET_FILE:atari>"
            "$<TARGET_FILE:qmmp-atari-helper>" "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/renderer-test.py")
        set_tests_properties(plugin-smoke PROPERTIES TIMEOUT 30)
    endif()
endif()
