cmake_minimum_required(VERSION 3.20)
project(FlowPilot VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(FP_WERROR "Treat warnings as errors" ON)
option(FP_BUILD_GUI "Build the GTK4 GUI" ON)
option(FP_SANITIZE "Build with ASan+UBSan" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug)
endif()

add_compile_definitions(_GNU_SOURCE FP_VERSION="${PROJECT_VERSION}")
# Strict set from the approved Phase 02 build spec (M0 added -Wconversion and -Wundef).
add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wformat=2 -Wundef
                    -Wwrite-strings -Wstrict-prototypes -Wmissing-prototypes -Wcast-align)
if(FP_WERROR)
  add_compile_options(-Werror)
endif()
if(FP_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0 gio-2.0 json-glib-1.0)
pkg_check_modules(SQLITE REQUIRED IMPORTED_TARGET sqlite3)

include_directories(${CMAKE_SOURCE_DIR}/include)

# ---- core library (everything except executables' main()) -----------------
file(GLOB FP_CORE_SOURCES CONFIGURE_DEPENDS
  shared/utilities/*.c shared/models/*.c shared/protocol/*.c
  engine/core/*.c engine/process/*.c engine/scheduler/*.c
  engine/monitoring/*.c engine/database/*.c engine/ipc/*.c)
add_library(flowpilot_core STATIC ${FP_CORE_SOURCES})
target_link_libraries(flowpilot_core PUBLIC PkgConfig::GLIB PkgConfig::SQLITE m)

add_executable(flowpilot-engine engine/main.c engine/engine.c)
target_link_libraries(flowpilot-engine PRIVATE flowpilot_core)

add_executable(fp-run tools/fp_run.c)
target_link_libraries(fp-run PRIVATE flowpilot_core)

add_executable(flowpilotctl tools/flowpilotctl.c)
target_link_libraries(flowpilotctl PRIVATE flowpilot_core)

# ---- GUI -------------------------------------------------------------------
if(FP_BUILD_GUI)
  pkg_check_modules(GTK4 IMPORTED_TARGET gtk4)
  if(GTK4_FOUND)
    file(GLOB FP_GUI_SOURCES CONFIGURE_DEPENDS app/gui/*.c)
    add_executable(flowpilot-gui ${FP_GUI_SOURCES})
    target_link_libraries(flowpilot-gui PRIVATE flowpilot_core PkgConfig::GTK4)
    target_compile_definitions(flowpilot-gui PRIVATE
                               FP_SOURCE_ICON_DIR="${CMAKE_SOURCE_DIR}/assets/icons")
    include(GNUInstallDirs)
    install(TARGETS flowpilot-gui flowpilot-engine fp-run flowpilotctl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(DIRECTORY assets/icons/hicolor DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)
    install(FILES assets/org.flowpilot.Desktop.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  else()
    message(WARNING "GTK4 not found - GUI will not be built")
  endif()
endif()

# ---- tests -----------------------------------------------------------------
enable_testing()
pkg_check_modules(CHECK REQUIRED IMPORTED_TARGET check)
add_subdirectory(tests)
