cmake_minimum_required(VERSION 3.16)
project(pc_power_monitor VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0 gobject-2.0 gio-2.0)
pkg_check_modules(JSON REQUIRED IMPORTED_TARGET json-glib-1.0)
pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
pkg_check_modules(SQLITE REQUIRED IMPORTED_TARGET sqlite3)
pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4)
pkg_check_modules(ADW REQUIRED IMPORTED_TARGET libadwaita-1)

add_library(pcpower_core STATIC
    src/common.cpp
    src/json_util.cpp
    src/config.cpp
    src/sensors.cpp
    src/storage.cpp
    src/metrics.cpp
    src/presentation.cpp
    src/icon.cpp
    src/rapl_core.cpp
    src/indicator.cpp
    src/daemon.cpp
)
target_include_directories(pcpower_core PUBLIC src)
target_link_libraries(pcpower_core PUBLIC
    PkgConfig::GLIB
    PkgConfig::JSON
    PkgConfig::CAIRO
    PkgConfig::SQLITE
    ${CMAKE_DL_LIBS}
)
target_compile_options(pcpower_core PRIVATE -Wall -Wextra)

add_executable(pc-power-tests
    tests/test_main.cpp
    tests/test_core.cpp
    tests/test_sensors.cpp
    tests/test_storage.cpp
    tests/test_metrics.cpp
    tests/test_presentation.cpp
    tests/test_icon.cpp
    tests/test_rapl.cpp
    tests/test_daemon.cpp
)
target_include_directories(pc-power-tests PRIVATE tests)
target_link_libraries(pc-power-tests PRIVATE pcpower_core)
target_compile_options(pc-power-tests PRIVATE -Wall -Wextra)

add_executable(pc-power
    src/main.cpp
    src/cli.cpp
    src/dashboard.cpp
)
target_link_libraries(pc-power PRIVATE pcpower_core PkgConfig::GTK4 PkgConfig::ADW)
target_compile_options(pc-power PRIVATE -Wall -Wextra)

add_executable(pc-power-rapl-helper
    src/rapl_helper_main.cpp
)
target_link_libraries(pc-power-rapl-helper PRIVATE pcpower_core)
target_compile_options(pc-power-rapl-helper PRIVATE -Wall -Wextra)

enable_testing()
add_test(NAME pc-power-tests COMMAND pc-power-tests)
