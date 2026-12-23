cmake_minimum_required(VERSION 3.16)
project(orrery VERSION 0.9.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(EMSCRIPTEN)
  # The browser build (web/README.md): the app only. The tests run natively.
  set(ORRERY_BUILD_TESTS_DEFAULT OFF)
else()
  set(ORRERY_BUILD_TESTS_DEFAULT ON)
endif()
option(ORRERY_BUILD_TESTS "Build the tests" ${ORRERY_BUILD_TESTS_DEFAULT})
option(ORRERY_WITH_STRATA "Build the renderer app on the Strata engine" ON)
option(ORRERY_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# The Strata commit the app is built against (strata.ref: the v0.8.0 tag).
# Pinned; bump deliberately.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/strata.ref" ORRERY_STRATA_REF_DEFAULT)
string(STRIP "${ORRERY_STRATA_REF_DEFAULT}" ORRERY_STRATA_REF_DEFAULT)
set(ORRERY_STRATA_REF "${ORRERY_STRATA_REF_DEFAULT}" CACHE STRING "Strata git ref (a full commit SHA)")

if(EMSCRIPTEN)
  # One exception mode for the whole module: Strata's (STRATA_WASM_EXCEPTIONS,
  # wasm by default; docs/WEB.md in Strata). orrery throws and catches too.
  set(STRATA_WASM_EXCEPTIONS "wasm" CACHE STRING "C++ exceptions in WebAssembly: wasm or js (Strata's option)")
  if(STRATA_WASM_EXCEPTIONS STREQUAL "wasm")
    set(ORRERY_WASM_EH_FLAG -fwasm-exceptions)
  else()
    set(ORRERY_WASM_EH_FLAG -fexceptions)
  endif()
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:${ORRERY_WASM_EH_FLAG}>")
  add_link_options(${ORRERY_WASM_EH_FLAG})
  # The data the page preloads (tools/make_web_data.py).
  set(ORRERY_WEB_DATA "${CMAKE_CURRENT_SOURCE_DIR}/build-web-data" CACHE PATH
      "Directory packaged as the browser build's /data (tools/make_web_data.py)")
endif()

function(orrery_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
    if(ORRERY_WARNINGS_AS_ERRORS)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
  endif()
endfunction()

# Ephemerides, orbits, the catalogue and the view maths: no GPU, no Strata.
add_library(orrery_core STATIC
  src/orrery/csv.cpp
  src/orrery/time.cpp
  src/orrery/spk.cpp
  src/orrery/kepler.cpp
  src/orrery/element_table.cpp
  src/orrery/system.cpp
  src/orrery/scale.cpp
  src/orrery/atmosphere.cpp
  src/orrery/flight.cpp
  src/orrery/missions.cpp
  src/orrery/records/record_book.cpp
  src/orrery/records/records_path.cpp)
target_include_directories(orrery_core PUBLIC src)
orrery_warnings(orrery_core)

# The mission records' adapters (files, the environment) and their composition
# root, kept out of orrery_core so the core cannot reach them
# (src/orrery/records/README.md).
add_library(orrery_records_adapters STATIC
  src/orrery/records/adapters/file_records_store.cpp
  src/orrery/records/adapters/process_environment.cpp
  src/orrery/records/service.cpp)
target_link_libraries(orrery_records_adapters PUBLIC orrery_core)
orrery_warnings(orrery_records_adapters)

if(ORRERY_BUILD_TESTS)
  enable_testing()
  foreach(t time kepler scale rotation csv spk flight atmosphere fuel element_table)
    add_executable(test_${t} tests/test_${t}.cpp)
    target_link_libraries(test_${t} PRIVATE orrery_core)
    orrery_warnings(test_${t})
    add_test(NAME ${t} COMMAND test_${t})
  endforeach()
  # Needs data/kernels/de440s.bsp and tests/data/vectors (tools/fetch_data.py all, then
  # tools/build_catalog.py).
  add_executable(test_ephemeris tests/test_ephemeris.cpp)
  target_link_libraries(test_ephemeris PRIVATE orrery_core)
  target_compile_definitions(test_ephemeris PRIVATE ORRERY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  orrery_warnings(test_ephemeris)
  add_test(NAME ephemeris COMMAND test_ephemeris)
  # Also needs the catalogue: every mission's bodies must exist at its date.
  add_executable(test_missions tests/test_missions.cpp)
  target_link_libraries(test_missions PRIVATE orrery_core)
  target_compile_definitions(test_missions PRIVATE ORRERY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  orrery_warnings(test_missions)
  add_test(NAME missions COMMAND test_missions)
  # Mission records written by released builds still load (tests/fixtures/README.md).
  add_executable(test_records tests/test_records.cpp)
  target_link_libraries(test_records PRIVATE orrery_core)
  target_compile_definitions(test_records PRIVATE ORRERY_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
  orrery_warnings(test_records)
  add_test(NAME records COMMAND test_records)
  # The records' ports: the RecordBook policy on a fake store, the adapters'
  # contract, and the records path's precedence on a fake environment.
  add_executable(test_record_book tests/test_record_book.cpp)
  target_link_libraries(test_record_book PRIVATE orrery_records_adapters)
  orrery_warnings(test_record_book)
  add_test(NAME record_book COMMAND test_record_book)
  find_program(ORRERY_NODE NAMES node nodejs)
  if(ORRERY_NODE)
    # The browser page's arcade milestones (web/shell.html).
    add_test(NAME web_milestones COMMAND "${ORRERY_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_milestones.cjs")
  endif()
  # The records' layers: the core and ports never include an adapter or the
  # service, and each port and adapter header holds one type.
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME records_layers COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_layers.py"
             "${CMAKE_CURRENT_SOURCE_DIR}/src/orrery/records" --inner record_book records_path ports)
  endif()
endif()

if(ORRERY_WITH_STRATA)
  cmake_minimum_required(VERSION 3.24)
  include(FetchContent)
  set(STRATA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(STRATA_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(strata
    GIT_REPOSITORY https://github.com/Preponderous-Software/strata.git
    GIT_TAG ${ORRERY_STRATA_REF})
  FetchContent_MakeAvailable(strata)

  # stb_image decodes the planet maps (third_party/stb/README.md); its own
  # translation unit, without the project's warning flags.
  add_library(orrery_stb STATIC third_party/stb/image_file.cpp)
  target_include_directories(orrery_stb SYSTEM PUBLIC third_party/stb)

  add_executable(orrery app/main.cpp app/renderer.cpp app/usda.cpp)
  target_include_directories(orrery PRIVATE app)
  target_link_libraries(orrery PRIVATE orrery_core orrery_records_adapters orrery_stb strata::static)
  target_compile_definitions(orrery PRIVATE ORRERY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  orrery_warnings(orrery)

  if(EMSCRIPTEN)
    # index.html + index.js + index.wasm + index.data: the whole site.
    if(NOT EXISTS "${ORRERY_WEB_DATA}/catalog/bodies.csv")
      message(FATAL_ERROR "no web data in ${ORRERY_WEB_DATA}: run tools/make_web_data.py first (web/README.md)")
    endif()
    set_target_properties(orrery PROPERTIES OUTPUT_NAME index SUFFIX ".html")
    target_link_options(orrery PRIVATE
      -sALLOW_MEMORY_GROWTH=1
      -sSTACK_SIZE=1MB
      -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,ENV
      "--preload-file=${ORRERY_WEB_DATA}@/data"
      "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html")
    set_property(TARGET orrery APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html")
    # The page's ?bench mode (web/bench.js) is served next to it.
    configure_file(web/bench.js "${CMAKE_CURRENT_BINARY_DIR}/bench.js" COPYONLY)
    # The loading shell (web/strata-kit, vendored from Strata) and its bridge
    # go inline into the page, with the download's size (web/strata_page.cmake).
    set_property(TARGET orrery APPEND PROPERTY LINK_DEPENDS
      "${CMAKE_CURRENT_SOURCE_DIR}/web/strata-kit/strata-loader.js"
      "${CMAKE_CURRENT_SOURCE_DIR}/web/strata-boot.js")
    add_custom_command(TARGET orrery POST_BUILD
      COMMAND "${CMAKE_COMMAND}" "-DHTML=$<TARGET_FILE:orrery>"
              "-DWASM=$<TARGET_FILE_DIR:orrery>/index.wasm" "-DDATA=$<TARGET_FILE_DIR:orrery>/index.data"
              "-DWEB=${CMAKE_CURRENT_SOURCE_DIR}/web" -P "${CMAKE_CURRENT_SOURCE_DIR}/web/strata_page.cmake"
      VERBATIM)
  endif()

  if(ORRERY_BUILD_TESTS)
    # Headless render smoke test: renders four views and checks the frames
    # are not blank. Needs a GL 4.5 context (llvmpipe is fine).
    add_test(NAME render_smoke COMMAND orrery --data "${CMAKE_CURRENT_SOURCE_DIR}/data" --smoke-test
             "${CMAKE_CURRENT_BINARY_DIR}/smoke")
    # A mission end to end in the app: the Moon run on the landing autopilot
    # (about 25 s of flight; 800 frames fly 26.7 s) completes.
    add_test(NAME mission_moon_run COMMAND orrery --data "${CMAKE_CURRENT_SOURCE_DIR}/data" --headless
             --mission moon-run --land --no-small-bodies --width 160 --height 90
             --frames "${CMAKE_CURRENT_BINARY_DIR}/mission_moon_run" --count 800 --step 0)
    set_tests_properties(mission_moon_run PROPERTIES PASS_REGULAR_EXPRESSION "mission moon-run complete")
    # The hot entry on the landing autopilot: from the Moon down through Earth's air, cool all the way.
    add_test(NAME mission_hot_entry COMMAND orrery --data "${CMAKE_CURRENT_SOURCE_DIR}/data" --headless
             --mission hot-entry --land --no-small-bodies --width 160 --height 90
             --frames "${CMAKE_CURRENT_BINARY_DIR}/mission_hot_entry" --count 1100 --step 0)
    set_tests_properties(mission_hot_entry PROPERTIES PASS_REGULAR_EXPRESSION "mission hot-entry complete")
    # The landing autopilot comes down through Earth's air softly and stays cool (heat under 50%),
    # and under its daytime sky no labels are drawn (Mercury and Venus are in view).
    add_test(NAME land_through_air COMMAND orrery --data "${CMAKE_CURRENT_SOURCE_DIR}/data" --headless
             --mode true --enlarge 1 --date 2026-11-24 --ship --target Earth --land --no-small-bodies
             --width 640 --height 360 --frames "${CMAKE_CURRENT_BINARY_DIR}/land_through_air" --count 1500 --step 0)
    # A glide at zero throttle from 500 m over Earth comes down softly (about 32 s).
    add_test(NAME glide_to_earth COMMAND orrery --data "${CMAKE_CURRENT_SOURCE_DIR}/data" --headless
             --date 2026-11-24 --enlarge 1 --ship --target Earth --altitude 0.5 --no-small-bodies
             --width 160 --height 90 --frames "${CMAKE_CURRENT_BINARY_DIR}/glide_to_earth" --count 1200 --step 0)
    set_tests_properties(glide_to_earth PROPERTIES PASS_REGULAR_EXPRESSION "touchdown soft on Earth, hottest 0%")
    set_tests_properties(land_through_air PROPERTIES PASS_REGULAR_EXPRESSION "touchdown soft on Earth, hottest [1-4]?[0-9]%, fuel [0-9]+%, 0 labels")
    # A command line the app cannot accept names what is wrong, prints the usage line and exits
    # non-zero before any data is loaded (so these need neither the JPL data nor a GL context).
    foreach(c "unknown_option|unknown option '--bogus'|--bogus"
              "bad_mode|--mode must be 'true' or 'compressed', not 'scaled'|--mode;scaled"
              "bad_number|--enlarge needs a number, not '5x'|--enlarge;5x"
              "bad_whole_number|--count needs a whole number, not '2.5'|--count;2.5"
              "bad_drive|--drive must be 1-[0-9]+|--drive;9"
              "bad_fuel|--fuel is a fraction of a tank, 0 to 1|--fuel;50"
              "bad_throttle|--throttle must be -0.25 to 1|--throttle;2"
              "bad_size|--width and --height must be positive|--width;0"
              "missing_value|--date needs a value|--date"
              "bad_date|bad --date '2026-02-30'|--date;2026-02-30")
      string(REPLACE "|" ";" parts "${c}")
      list(GET parts 0 name)
      list(GET parts 1 message)
      list(SUBLIST parts 2 -1 cli_args)
      add_test(NAME cli_${name} COMMAND orrery ${cli_args})
      set_tests_properties(cli_${name} PROPERTIES PASS_REGULAR_EXPRESSION "orrery: ${message}.*usage: orrery")
    endforeach()
  endif()
endif()
