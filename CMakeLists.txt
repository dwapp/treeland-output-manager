cmake_minimum_required(VERSION 3.18)

project(treeland-output-manager
    VERSION 0.1.0
    DESCRIPTION "Standalone display management app for Treeland"
    LANGUAGES CXX C
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

set(QT_NS Qt6)
set(DTK_NS Dtk6)

find_package(PkgConfig REQUIRED)
find_package(${QT_NS} 6.8 REQUIRED COMPONENTS
    Core Gui Quick Qml WaylandClient Concurrent DBus
)
find_package(${DTK_NS} REQUIRED COMPONENTS Core Gui Declarative)
find_package(TreelandProtocols 0.8 REQUIRED)

pkg_check_modules(WaylandClient REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(WLR_PROTOCOLS REQUIRED wlr-protocols)
pkg_check_modules(FFMPEGTHUMBNAILER REQUIRED IMPORTED_TARGET libffmpegthumbnailer)

execute_process(
    COMMAND pkg-config --variable=pkgdatadir wlr-protocols
    OUTPUT_VARIABLE WLR_PROTOCOLS_XML_DIR
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

# ---- wayland client protocol wrapper (object library) ----
file(GLOB_RECURSE WAYLAND_CLIENT_SRCS
    "src/display/wayland/client/*.cpp"
    "src/display/wayland/client/*.h"
)

add_library(display-wayland-client OBJECT ${WAYLAND_CLIENT_SRCS})

qt_generate_wayland_protocol_client_sources(display-wayland-client
    FILES
        ${WLR_PROTOCOLS_XML_DIR}/unstable/wlr-output-management-unstable-v1.xml
        ${TREELAND_PROTOCOLS_DATA_DIR}/treeland-output-manager-unstable-v2.xml
        ${TREELAND_PROTOCOLS_DATA_DIR}/treeland-output-uuid-unstable-v1.xml
        ${TREELAND_PROTOCOLS_DATA_DIR}/treeland-output-uuid-head-unstable-v1.xml
        ${TREELAND_PROTOCOLS_DATA_DIR}/treeland-output-group-manager-unstable-v1.xml
        ${TREELAND_PROTOCOLS_DATA_DIR}/treeland-wallpaper-manager-unstable-v1.xml
)

target_compile_options(display-wayland-client PRIVATE -fpic)

set_source_files_properties(
    ${CMAKE_CURRENT_BINARY_DIR}/qwayland-treeland-output-uuid-head-unstable-v1.cpp
    PROPERTIES
        COMPILE_OPTIONS "-include;wayland-treeland-output-uuid-unstable-v1-client-protocol.h"
)

target_include_directories(display-wayland-client
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src/display/wayland/client"
)

target_link_libraries(display-wayland-client
    PUBLIC
        ${QT_NS}::Core
        ${QT_NS}::Gui
        ${QT_NS}::WaylandClient
        PkgConfig::WaylandClient
)

# ---- display backend (static library) ----
file(GLOB_RECURSE DISPLAY_SRCS
    "src/display/operation/*.cpp"
    "src/display/operation/*.h"
)

add_library(display-backend STATIC ${DISPLAY_SRCS})

target_include_directories(display-backend PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/display/operation"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/display/operation/private"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/display/operation/private/types"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/display/wayland/client"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/shared"
)

target_link_libraries(display-backend PUBLIC
    ${QT_NS}::Core
    ${QT_NS}::Gui
    ${QT_NS}::Quick
    ${QT_NS}::DBus
    ${QT_NS}::Concurrent
    ${DTK_NS}::Core
    ${DTK_NS}::Gui
)

target_include_directories(display-backend PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
)

# ---- wallpaper thumbnail helper ----
add_library(wallpaper-thumbnailer MODULE
    src/shared/wallpaperthumbnailbackend.cpp
)
target_link_libraries(wallpaper-thumbnailer PRIVATE
    ${QT_NS}::Core
    PkgConfig::FFMPEGTHUMBNAILER
)

add_library(wallpaper-utils STATIC
    src/shared/wallpaperthumbnailutils.cpp
    src/shared/dccbenchmark.cpp
)
set_target_properties(wallpaper-utils PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(wallpaper-utils PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/shared"
)
target_link_libraries(wallpaper-utils PUBLIC
    ${QT_NS}::Core
    ${QT_NS}::Concurrent
)
add_dependencies(wallpaper-utils wallpaper-thumbnailer)
target_compile_definitions(wallpaper-utils PRIVATE
    DCC_WALLPAPER_THUMBNAILER_FILENAME="$<TARGET_FILE_NAME:wallpaper-thumbnailer>"
    DCC_WALLPAPER_THUMBNAILER_INSTALL_PATH="${CMAKE_INSTALL_FULL_LIBDIR}/$<TARGET_FILE_NAME:wallpaper-thumbnailer>"
)

# ---- executable ----
add_executable(treeland-output-manager
    src/main.cpp
)

target_link_libraries(treeland-output-manager PRIVATE
    display-backend
    wallpaper-utils
    $<TARGET_OBJECTS:display-wayland-client>
    ${QT_NS}::Core
    ${QT_NS}::Gui
    ${QT_NS}::Quick
    ${QT_NS}::Qml
    ${QT_NS}::WaylandClient
    ${DTK_NS}::Core
    ${DTK_NS}::Gui
    ${DTK_NS}::Declarative
    PkgConfig::WaylandClient
)

# ---- QML resources ----
set(QML_FILES
    src/qml/Main.qml
)

qt_add_resources(treeland-output-manager "app_qml"
    PREFIX "/"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/src/qml"
    FILES ${QML_FILES}
)

qt_add_resources(treeland-output-manager "app_icons"
    PREFIX "/icons/deepin/builtin"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/src/display/operation/qrc"
    FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/display/operation/qrc/icons/dcc_nav_display_42px.svg"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/display/operation/qrc/icons/dcc_nav_display_84px.svg"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/display/operation/qrc/actions/dcc_break_32px.svg"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/display/operation/qrc/actions/dcc_brightnesslow_32px.svg"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/display/operation/qrc/actions/dcc_brightnesshigh_32px.svg"
)

install(TARGETS treeland-output-manager
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(TARGETS wallpaper-thumbnailer
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(FILES misc/org.deepin.dde.control-center.display.json
    DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/dsg/configs/org.deepin.dde.control-center
)
