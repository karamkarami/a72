# Linux receiver for Ethernet DDC capture, board control and the optional Qt PPI.
cmake_minimum_required(VERSION 3.21)
project(radar_receiver LANGUAGES C)   # Linux project (radar_receiver_linux)

option(RADAR_WITH_QT     "Build the Qt PPI display (Qt 6 or Qt 5 Widgets)" ON)
option(RADAR_OPENMP      "Use OpenMP for the DDC simulator tools"           ON)
option(RADAR_NATIVE      "Optimise for the CPU of the build machine"       ON)
option(RADAR_BUILD_TESTS "Build the unit tests (ctest)"                    ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Qt from the distribution (qt6-base-dev or qtbase5-dev) is found without a path;
# another Qt: -DCMAKE_PREFIX_PATH=<Qt>/lib/cmake

# Compiler flags. The configuration and display use IEEE NaN values.
include(CheckCCompilerFlag)
if(MSVC)
    add_compile_options(/W3 /fp:precise)
    string(APPEND CMAKE_C_FLAGS_RELEASE " /O2")
    if(RADAR_NATIVE)
        # MSVC has no "native": AVX2 (every Intel Core CPU since 2013)
        add_compile_options(/arch:AVX2)
    endif()
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra -fno-math-errno)
    set(CMAKE_C_FLAGS_RELEASE "-O3 -DNDEBUG")
    set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")
    if(RADAR_NATIVE)
        check_c_compiler_flag(-march=native RADAR_HAS_MARCH_NATIVE)
        if(RADAR_HAS_MARCH_NATIVE)
            add_compile_options(-march=native)
        else()
            message(STATUS "The compiler does not accept -march=native: generic optimisation")
        endif()
    endif()
endif()

# ---------------------------------------------------------------------------
# Compiled configuration catalog and the expression parser for --set overrides.
# ---------------------------------------------------------------------------
add_library(radar_values STATIC tools/catalog.c tools/mfile.c src/catalog_checksum.c)
target_include_directories(radar_values PUBLIC config tools)
target_compile_definitions(radar_values PRIVATE RADAR_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(NOT WIN32)
    target_link_libraries(radar_values PUBLIC m)
endif()

# Receiver library
# ---------------------------------------------------------------------------
add_library(radar_core STATIC
    src/config.c
    src/config_default.c
    src/cfar_settings.c
    src/extractor.c
    src/tracker.c
    src/tracker_ekf.c
    src/tracker_pmbm.c
    src/tracker_tomht.c
    src/processor.c
    src/udp_input.c
    src/board_link.c
    src/serial_out.c
    src/platform.c
    src/input_thread.c
    src/logger.c
    src/params_mat.c
    tools/mat_write.c
)
target_include_directories(radar_core PUBLIC src)
target_include_directories(radar_core PRIVATE tools)       # mat_write.h (the log files)

if(RADAR_OPENMP)
    find_package(OpenMP COMPONENTS C)
endif()
find_package(Threads REQUIRED)
target_link_libraries(radar_core PUBLIC Threads::Threads radar_values)
if(WIN32)
    target_link_libraries(radar_core PUBLIC ws2_32)
else()
    target_link_libraries(radar_core PUBLIC m)
endif()

# ---------------------------------------------------------------------------
# Optional Qt PPI
# ---------------------------------------------------------------------------
set(RADAR_QT_FOUND OFF)
if(RADAR_WITH_QT)
    # Qt's CMake packages need C++ enabled before they are searched
    include(CheckLanguage)
    check_language(CXX)
    if(CMAKE_CXX_COMPILER)
        enable_language(CXX)
        set(CMAKE_CXX_STANDARD 17)
        set(CMAKE_CXX_STANDARD_REQUIRED ON)
        find_package(QT NAMES Qt6 Qt5 COMPONENTS Widgets QUIET)
    else()
        message(WARNING "No C++ compiler: building without the PPI display")
    endif()
    if(QT_FOUND AND QT_VERSION VERSION_LESS 5.12)
        message(WARNING "Qt ${QT_VERSION} is too old (5.12 or newer is needed): building without the PPI display")
        set(QT_FOUND OFF)
    endif()
    if(QT_FOUND)
        find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Widgets REQUIRED)
        find_package(Threads REQUIRED)
        add_library(radar_ppi STATIC src/ppi_qt.cpp src/ppi.qrc)          # ppi.qrc: the program icon
        set_target_properties(radar_ppi PROPERTIES AUTOMOC ON AUTORCC ON)
        target_include_directories(radar_ppi PUBLIC src)
        target_link_libraries(radar_ppi PUBLIC Qt${QT_VERSION_MAJOR}::Widgets Threads::Threads)
        set(RADAR_QT_FOUND ON)
        message(STATUS "PPI display: Qt ${QT_VERSION}")
    else()
        message(WARNING "Qt Widgets not found: building without the PPI display")
    endif()
endif()

# ---------------------------------------------------------------------------
# Receiver program
# ---------------------------------------------------------------------------
add_executable(radar_receiver src/main.c)
if(WIN32)                                   # the program icon of radar_receiver.exe (Explorer, taskbar)
    enable_language(RC)
    target_sources(radar_receiver PRIVATE src/radar_receiver.rc)
endif()
target_link_libraries(radar_receiver PRIVATE radar_core radar_board)
if(RADAR_QT_FOUND)
    target_compile_definitions(radar_receiver PRIVATE RADAR_WITH_QT)
    target_link_libraries(radar_receiver PRIVATE radar_ppi)
    # The C main program links with the C++ PPI library.
    set_target_properties(radar_receiver PROPERTIES LINKER_LANGUAGE CXX)
endif()

# Reading the DDC files of the simulator (ddc_<n>.mat) and its input files
# (inputs/*.mat). Compressed MAT-files (save -v7) are inflated with zlib when
# it is found, else with the built-in inflate of mat_file.c (a little slower).
add_library(radar_ddc_files STATIC tools/mat_file.c tools/ddc_files.c)
target_include_directories(radar_ddc_files PUBLIC tools)
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
    target_compile_definitions(radar_ddc_files PRIVATE RADAR_HAVE_ZLIB)
    target_link_libraries(radar_ddc_files PRIVATE ZLIB::ZLIB)
    message(STATUS "DDC files: -v6 and compressed -v7 MAT-files (zlib)")
else()
    message(STATUS "zlib not found: compressed -v7 MAT-files are read with the built-in inflate")
endif()
if(NOT WIN32)
    target_link_libraries(radar_ddc_files PUBLIC m)
endif()

# The PPI and board worker select modes and settings from the compiled catalog.
add_library(radar_board STATIC src/board_control.c src/radar_settings.c tools/export_config.c)
target_include_directories(radar_board PUBLIC src tools)
target_compile_definitions(radar_board PRIVATE RADAR_EXPORT_LIBRARY)
target_link_libraries(radar_board PUBLIC radar_core radar_ddc_files)
if(RADAR_QT_FOUND)
    target_link_libraries(radar_ppi PUBLIC radar_board)
endif()

# Sends the DDC files (ddc_<n>.mat) or a recorded stream (--record) over UDP
# with the real PRI timing
add_executable(radar_stream_send tools/stream_send.c)
target_link_libraries(radar_stream_send PRIVATE radar_core radar_ddc_files)

# Export the native catalog or the active receiver records with optional overrides.
add_executable(radar_export_config tools/export_config.c tools/catalog_write.c)
target_link_libraries(radar_export_config PRIVATE radar_values radar_ddc_files)
target_compile_definitions(radar_export_config PRIVATE RADAR_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(NOT WIN32)
    target_link_libraries(radar_export_config PRIVATE m)
endif()

# The DDC files of the simulator without MATLAB (as generate_ddc_files.m): a run
# configuration "radar_generate_ddc" in CLion. It uses the compiled catalog and
# input data, and simulates every active PRI up to the DDC output (targets, terrain
# clutter, leakage, STC, noise, ADC, fixed-point DDC; PRIs in parallel with OpenMP)
# and writes ddc_<n>.mat (and pulse_<n>.mat) as MATLAB does; see --help.
add_executable(radar_generate_ddc tools/generate_ddc.c tools/mat_write.c)
target_include_directories(radar_generate_ddc PRIVATE tools)
target_link_libraries(radar_generate_ddc PRIVATE radar_values radar_ddc_files)
if(ZLIB_FOUND)
    target_compile_definitions(radar_generate_ddc PRIVATE RADAR_HAVE_ZLIB)   # -v7: compressed MAT-files
    target_link_libraries(radar_generate_ddc PRIVATE ZLIB::ZLIB)
endif()
if(RADAR_OPENMP AND OpenMP_C_FOUND)
    target_link_libraries(radar_generate_ddc PRIVATE OpenMP::OpenMP_C)
endif()
if(NOT WIN32)
    target_link_libraries(radar_generate_ddc PRIVATE m)
endif()

# The simulator of radar_generate_ddc in real time: every PRI goes to the receiver over UDP at its
# PRI time (RDDC or VBDR), the board commands of the receiver change its mode and settings: a run
# configuration "radar_live_sim" in CLion (until Ctrl+C; see --help and README "radar_live_sim").
add_executable(radar_live_sim tools/generate_ddc.c)
target_include_directories(radar_live_sim PRIVATE tools src)
target_compile_definitions(radar_live_sim PRIVATE RADAR_LIVE_SIM)
if(NOT WIN32)
    target_compile_definitions(radar_live_sim PRIVATE _POSIX_C_SOURCE=200809L)
endif()
target_link_libraries(radar_live_sim PRIVATE radar_board radar_ddc_files)
if(ZLIB_FOUND)
    target_compile_definitions(radar_live_sim PRIVATE RADAR_HAVE_ZLIB)
    target_link_libraries(radar_live_sim PRIVATE ZLIB::ZLIB)
endif()
if(RADAR_OPENMP AND OpenMP_C_FOUND)
    target_link_libraries(radar_live_sim PRIVATE OpenMP::OpenMP_C)
endif()

# Windows: copy the Qt DLLs and plugins next to a program that uses the PPI,
# so it starts without Qt's bin folder on PATH.
function(radar_deploy_qt target)
    if(WIN32 AND RADAR_QT_FOUND)
        get_target_property(qmake Qt${QT_VERSION_MAJOR}::qmake IMPORTED_LOCATION)
        get_filename_component(qtBin "${qmake}" DIRECTORY)
        find_program(WINDEPLOYQT windeployqt HINTS "${qtBin}")
        if(WINDEPLOYQT)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND "${WINDEPLOYQT}" --no-translations --no-compiler-runtime "$<TARGET_FILE:${target}>"
                COMMENT "windeployqt ${target}")
        else()
            message(WARNING "windeployqt not found: add Qt's bin folder to PATH to run ${target}")
        endif()
    endif()
endfunction()
radar_deploy_qt(radar_receiver)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(RADAR_BUILD_TESTS)
    enable_testing()

    add_executable(test_core tests/test_core.c)
    target_link_libraries(test_core PRIVATE radar_core)
    add_test(NAME core COMMAND test_core --embedded)
    # Capture accepts the existing phase-coded and single-channel configurations.
    add_test(NAME core_phasecode COMMAND test_core ${CMAKE_CURRENT_SOURCE_DIR}/config/radar_config_phasecode.bin)
    add_test(NAME core_1ch COMMAND test_core ${CMAKE_CURRENT_SOURCE_DIR}/config/radar_config_1ch.bin)

    add_test(NAME extractor COMMAND test_core)

    add_executable(test_tracker tests/test_tracker.c)
    target_link_libraries(test_tracker PRIVATE radar_core)
    add_test(NAME tracker COMMAND test_tracker ${CMAKE_CURRENT_BINARY_DIR}/radar_config_exported.bin)

    add_executable(test_ddc_files tests/test_ddc_files.c)
    target_link_libraries(test_ddc_files PRIVATE radar_core radar_ddc_files)
    if(ZLIB_FOUND)
        target_compile_definitions(test_ddc_files PRIVATE RADAR_HAVE_ZLIB)   # writes compressed files
        target_link_libraries(test_ddc_files PRIVATE ZLIB::ZLIB)
    endif()
    add_test(NAME ddc_files COMMAND test_ddc_files)
    # Capture logging: raw DDC files and empty detection records, read back
    add_test(NAME log_files COMMAND test_ddc_files --log ${CMAKE_CURRENT_SOURCE_DIR}/config/radar_config_1ch.bin)

    add_executable(test_catalog_numeric tests/test_catalog_numeric.c)
    target_link_libraries(test_catalog_numeric PRIVATE radar_values)
    add_test(NAME catalog_numeric COMMAND test_catalog_numeric)

    # The optional source importer uses only files generated by its own test.
    add_executable(test_mfile tests/test_mfile.c)
    target_link_libraries(test_mfile PRIVATE radar_values)
    add_test(NAME mfile COMMAND test_mfile)
    add_test(NAME export_config COMMAND radar_export_config --quiet
             --out ${CMAKE_CURRENT_BINARY_DIR}/radar_config_exported.bin)
    add_test(NAME core_exported COMMAND test_core ${CMAKE_CURRENT_BINARY_DIR}/radar_config_exported.bin)
    set_tests_properties(export_config PROPERTIES FIXTURES_SETUP exported_config)
    set_tests_properties(core_exported tracker PROPERTIES FIXTURES_REQUIRED exported_config)
    # Catalog options exported and loaded by the capture receiver: one sub-pulse off, the sub-pulses on their
    # own carriers with the clutter filter up to 50 km and a CPI of 96 pulses, the TOMHT tracker,
    # the scan-to-scan PRF, radar mode 1, a sparse mode list with only the long pulse, radar mode 2 (short pulse sent at
    # 11 us, receive windows set in the PRI), the Blackman Doppler window and "agility": stagger pair 3,
    # phase codes 2 / 4 and a manual DDC record (1800 samples from 0 us)
    set(test_channels "cfg.modes.available = [2 0]; cfg.modes.active = 2; cfg = apply_radar_mode(cfg); cfg.rx.nChannelsUsedDbf = [8 4 7 2]; cfg.board.replyPort = 15100;")
    foreach(variant IN ITEMS short_off long_off carriers tomht scan2scan lfm_mode sparse_modes mode2 blackman agility slc
                             ce nufft channels windows)
        if(variant STREQUAL "short_off")
            set(stmt "cfg.wave.short.enable = false;")
        elseif(variant STREQUAL "long_off")
            set(stmt "cfg.wave.long.enable = false;")
        elseif(variant STREQUAL "carriers")
            set(stmt "cfg.wave.short.fc_Hz = 165e6; cfg.wave.long.fc_Hz = 175e6; cfg.mti.maxRange_m = 50e3; cfg.proc.cpiMode = 'manual'; cfg.proc.cpiLength = 96;")
        elseif(variant STREQUAL "tomht")
            set(stmt "cfg.track.method = 'tomht';")
        elseif(variant STREQUAL "scan2scan")
            # scan-to-scan PRF: one set of slow-time settings per PRF, the switch (test_core)
            set(stmt "cfg.prf.mode = 'scan2scan';")
        elseif(variant STREQUAL "lfm_mode")
            # Select radar mode 1 (LFM sub-pulses) from the catalog.
            set(stmt "cfg.modes.active = 1; cfg = apply_radar_mode(cfg);")
        elseif(variant STREQUAL "mode2")
            # radar mode 2: every setting of its mode file (timing, receive windows, processing)
            set(stmt "cfg.modes.active = 2; cfg = apply_radar_mode(cfg);")
        elseif(variant STREQUAL "blackman")
            set(stmt "cfg.proc.dopplerWindow = 'blackman';")
        elseif(variant STREQUAL "ce")
            # the censored CFAR (CE): its detector and the Pfa from the table of its statistic
            set(stmt "cfg.cfar.type = 'ce';")
        elseif(variant STREQUAL "nufft")
            # staggered PRF with the NUFFT Doppler processing (Chebyshev window of the non-uniform samples)
            set(stmt "cfg.prf.mode = 'staggered'; cfg.proc.staggerDoppler = 'nufft'; cfg.proc.nufft.window = 'chebyshev';")
        elseif(variant STREQUAL "channels")
            # Four nonconsecutive DBF elements in a nonascending capture order.
            set(stmt "${test_channels}")
        elseif(variant STREQUAL "slc")
            # DBF and auxiliary channels partition the default 24 elements.
            set(stmt "cfg.rx.nChannelsUsedDbf = 1:20; cfg.rx.nChannelsUsedSlc = 21:24; cfg.slc.enable = true;")
        elseif(variant STREQUAL "windows")
            # LFM mode with a Kaiser range window and a Taylor Doppler window
            set(stmt "cfg.modes.active = 1; cfg = apply_radar_mode(cfg); cfg.proc.rangeWindow = 'kaiser'; cfg.proc.dopplerWindow = 'taylor';")
        elseif(variant STREQUAL "agility")
            set(stmt "cfg.prf.mode = 'staggered'; cfg.prf.staggerSet = 3; cfg.wave.short.codeIndex = 2; cfg.wave.long.codeIndex = 4; cfg.rx.manualDdc = true; cfg.rx.nDdc = 1800; cfg.rx.ddcT0_s = 0;")
        else()
            # An out-of-order list: number 2 is first, number 0 second.
            set(stmt "cfg.modes.available = [2 0]; cfg.modes.active = 2; cfg = apply_radar_mode(cfg); cfg.wave.short.enable = false;")
        endif()
        add_test(NAME export_${variant} COMMAND radar_export_config --quiet --set "${stmt}"
                 --out ${CMAKE_CURRENT_BINARY_DIR}/radar_config_${variant}.bin)
        add_test(NAME core_${variant} COMMAND test_core ${CMAKE_CURRENT_BINARY_DIR}/radar_config_${variant}.bin)
        set_tests_properties(export_${variant} PROPERTIES FIXTURES_SETUP exported_${variant})
        set_tests_properties(core_${variant} PROPERTIES FIXTURES_REQUIRED exported_${variant})
    endforeach()
    # Compile an independently exported header, then compare its named fields
    # and decoded channel mapping with the binary export of the same settings.
    set(channel_header "${CMAKE_CURRENT_BINARY_DIR}/test_channels.h")
    file(GLOB config_inputs CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../inputs/*.mat")
    add_custom_command(OUTPUT "${channel_header}"
        COMMAND radar_export_config --quiet --set "${test_channels}" --out "${channel_header}"
        DEPENDS radar_export_config ${config_inputs}
        VERBATIM)
    add_executable(test_config_header EXCLUDE_FROM_ALL tests/test_config_header.c tools/catalog.c "${channel_header}")
    target_compile_definitions(test_config_header PRIVATE RADAR_CONFIG_HEADER="${channel_header}"
                               RADAR_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(test_config_header PRIVATE radar_board)
    set(mismatch_reference "${CMAKE_CURRENT_BINARY_DIR}/test_channels_mismatch.bin")
    add_test(NAME export_channels_mismatch COMMAND radar_export_config --quiet --set "${test_channels}"
             --set "cfg.modes.active = 0; cfg = apply_radar_mode(cfg);" --out "${mismatch_reference}")
    set_tests_properties(export_channels_mismatch PROPERTIES FIXTURES_SETUP exported_channels_mismatch)
    add_test(NAME exported_header COMMAND test_config_header ${CMAKE_CURRENT_BINARY_DIR}/radar_config_channels.bin
             "${mismatch_reference}")
    # Rebuild against an edited source field with stale precomputed records.
    set(edited_header "${CMAKE_CURRENT_BINARY_DIR}/test_edited_catalog.h")
    add_custom_command(OUTPUT "${edited_header}"
        COMMAND ${CMAKE_COMMAND} "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/config/radar_config.h"
                "-DOUTPUT=${edited_header}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/edited_catalog.cmake"
        DEPENDS config/radar_config.h tests/edited_catalog.cmake
        VERBATIM)
    add_executable(test_edited_config EXCLUDE_FROM_ALL tests/test_edited_config.c tools/catalog.c "${edited_header}")
    target_compile_definitions(test_edited_config PRIVATE RADAR_CONFIG_HEADER="${edited_header}"
                               RADAR_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(test_edited_config PRIVATE radar_board)
    add_test(NAME edited_catalog COMMAND test_edited_config)
    # These fixtures exercise the shipped default profile. A build with a user's
    # own mode IDs or antenna count must never evaluate the test-only settings.
    add_test(NAME build_catalog_tests COMMAND ${CMAKE_COMMAND} --build "${CMAKE_BINARY_DIR}"
             --config "$<CONFIG>" --target test_config_header test_edited_config)
    set_tests_properties(build_catalog_tests PROPERTIES FIXTURES_SETUP catalog_tests_built)
    set_tests_properties(exported_header PROPERTIES FIXTURES_REQUIRED "exported_channels;exported_channels_mismatch;catalog_tests_built")
    set_tests_properties(edited_catalog PROPERTIES FIXTURES_REQUIRED catalog_tests_built)
    add_test(NAME tracker_tomht COMMAND test_tracker ${CMAKE_CURRENT_BINARY_DIR}/radar_config_tomht.bin)
    set_tests_properties(tracker_tomht PROPERTIES FIXTURES_REQUIRED exported_tomht)
    # radar_generate_ddc: a few PRIs of the default configuration (targets, terrain clutter,
    # noise), read back as DDC files
    add_test(NAME generate_ddc COMMAND radar_generate_ddc --quiet --no-raw --max-pulses 4
             --out ${CMAKE_CURRENT_BINARY_DIR}/generated_ddc --set "cfg.sim.sectors_deg = [42 43];")
    add_test(NAME generated_ddc_files COMMAND test_ddc_files ${CMAKE_CURRENT_BINARY_DIR}/generated_ddc 24)
    set_tests_properties(generate_ddc PROPERTIES FIXTURES_SETUP generated_ddc)
    add_test(NAME stream_default_format COMMAND radar_stream_send ${CMAKE_CURRENT_BINARY_DIR}/generated_ddc
             --no-board --port 50470 --speed 0 --quiet)
    set_tests_properties(generated_ddc_files stream_default_format PROPERTIES FIXTURES_REQUIRED generated_ddc)
    set_tests_properties(stream_default_format PROPERTIES PASS_REGULAR_EXPRESSION "Sent [0-9]+ datagrams, 4 PRIs")

    # Board commands and Radar Settings on a loopback board.
    add_executable(test_board tests/test_board.c)
    target_link_libraries(test_board PRIVATE radar_board)
    add_test(NAME board COMMAND test_board)
    # radar_live_sim: a short run (fidelity fast, one element, no board) and a VBDR run of the full simulation
    add_test(NAME live_sim_fast COMMAND radar_live_sim --quiet --no-board --fidelity fast --max-pulses 300 --port 50471
             --set "cfg.ant.nElements = 1;" --set "cfg.clutter.enable = false;")
    add_test(NAME live_sim_vbdr COMMAND radar_live_sim --quiet --no-board --format vbdr --max-pulses 20 --speed 0.1 --port 50472
             --set "cfg.sim.sectors_deg = [0 1];" --set "cfg.rx.nChannelsUsedDbf = 1:4;")
    add_executable(test_udp_input tests/test_udp_input.c)
    target_link_libraries(test_udp_input PRIVATE radar_core)
    add_test(NAME udp_input COMMAND test_udp_input)

    if(NOT WIN32)
        add_executable(test_receiver_cli tests/test_receiver_cli.c)
        target_link_libraries(test_receiver_cli PRIVATE radar_core radar_ddc_files)
        add_test(NAME receiver_embedded COMMAND test_receiver_cli $<TARGET_FILE:radar_receiver>)
        add_test(NAME receiver_cli COMMAND test_receiver_cli $<TARGET_FILE:radar_receiver>
                 ${CMAKE_CURRENT_SOURCE_DIR}/config/radar_config_1ch.bin)

        add_executable(test_serial tests/test_serial.c)
        target_link_libraries(test_serial PRIVATE radar_core)
        find_library(UTIL_LIBRARY util)
        if(UTIL_LIBRARY)
            target_link_libraries(test_serial PRIVATE ${UTIL_LIBRARY})
        endif()
        add_test(NAME serial COMMAND test_serial)
    endif()

    if(RADAR_QT_FOUND)
        add_executable(test_ppi tests/test_ppi.c)
        target_link_libraries(test_ppi PRIVATE radar_ppi)
        set_target_properties(test_ppi PROPERTIES LINKER_LANGUAGE CXX)
        add_test(NAME ppi COMMAND test_ppi ${CMAKE_CURRENT_BINARY_DIR}/ppi_test.png)
        set_tests_properties(ppi PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

        # interaction (mouse, wheel, keys): the test includes ppi_qt.cpp
        add_executable(test_ppi_interactive tests/test_ppi_interactive.cpp src/ppi.qrc)
        set_target_properties(test_ppi_interactive PROPERTIES AUTORCC ON)
        target_include_directories(test_ppi_interactive PRIVATE src)
        target_link_libraries(test_ppi_interactive PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Threads::Threads radar_board)
        add_test(NAME ppi_interactive COMMAND test_ppi_interactive ${CMAKE_CURRENT_BINARY_DIR})
        set_tests_properties(ppi_interactive PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        radar_deploy_qt(test_ppi_interactive)
        radar_deploy_qt(test_ppi)
    endif()
endif()
