cmake_minimum_required(VERSION 3.22)
project(Wayloom VERSION 0.5.4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS
    Core
    DBus
    Gui
    Network
    Widgets
    OpenGL
    OpenGLWidgets
    WebEngineCore
    WebEngineWidgets
    WaylandClient
)

find_package(LayerShellQt REQUIRED)
find_package(PkgConfig REQUIRED)
find_package(OpenGL REQUIRED)

pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11 xext xcomposite xfixes)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0)
pkg_check_modules(LIBEI IMPORTED_TARGET libei-1.0)

add_executable(wayloom
    src/main.cpp
    src/core/WallpaperItem.h
    src/core/WorkshopScanner.h
    src/core/WorkshopScanner.cpp
    src/core/WorkshopApiClient.h
    src/core/WorkshopApiClient.cpp
    src/core/ProtonFinder.h
    src/core/ProtonFinder.cpp
    src/core/ConfigManager.h
    src/core/ConfigManager.cpp
    src/core/HotkeyManager.h
    src/core/HotkeyManager.cpp
    src/core/FullscreenMonitor.h
    src/core/FullscreenMonitor.cpp
    src/core/AudioActivityMonitor.h
    src/core/AudioActivityMonitor.cpp
    src/core/HostEnv.h
    src/core/HardwareDetector.h
    src/core/HardwareDetector.cpp
    src/core/I18n.h
    src/core/I18n.cpp
    src/wayland/LayerHostWindow.h
    src/wayland/LayerHostWindow.cpp
    src/backends/WallpaperBackend.h
    src/backends/MpvVideoBackend.h
    src/backends/MpvVideoBackend.cpp
    src/backends/WebEngineBackend.h
    src/backends/WebEngineBackend.cpp
    src/backends/X11FrameCapturer.h
    src/backends/X11FrameCapturer.cpp
    src/backends/PipeWireFrameCapturer.h
    src/backends/PipeWireFrameCapturer.cpp
    src/backends/GamescopeInputBridge.h
    src/backends/GamescopeInputBridge.cpp
    src/backends/ProtonBridgeBackend.h
    src/backends/ProtonBridgeBackend.cpp
    src/backends/NativeSceneBackend.h
    src/backends/NativeSceneBackend.cpp
    src/core/WallpaperManager.h
    src/core/WallpaperManager.cpp
    src/ui/MainWindow.h
    src/ui/MainWindow.cpp
    src/ui/MonitorDialog.h
    src/ui/MonitorDialog.cpp
    src/ui/HotkeyDialog.h
    src/ui/HotkeyDialog.cpp
    src/ui/DiscoverBrowser.h
    src/ui/DiscoverBrowser.cpp
    src/ui/SettingsDialog.h
    src/ui/SettingsDialog.cpp
    src/ui/PlaylistBar.h
    src/ui/PlaylistBar.cpp
    src/ui/WorkshopBrowser.h
    src/ui/WorkshopBrowser.cpp
    src/ui/WallpaperCard.h
    src/ui/WallpaperCard.cpp
    src/ui/UiIcons.h
    src/ui/UiIcons.cpp
    resources/wayloom.qrc
)

target_include_directories(wayloom PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(wayloom PRIVATE
    Qt6::Core
    Qt6::DBus
    Qt6::Gui
    Qt6::Network
    Qt6::Widgets
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    Qt6::WebEngineCore
    Qt6::WebEngineWidgets
    Qt6::WaylandClient
    LayerShellQt::Interface
    OpenGL::GL
    PkgConfig::MPV
    PkgConfig::X11
    PkgConfig::GST
)

if(LIBEI_FOUND)
    target_compile_definitions(wayloom PRIVATE WAYLOOM_HAS_LIBEI=1)
    target_link_libraries(wayloom PRIVATE PkgConfig::LIBEI)
endif()

target_compile_options(wayloom PRIVATE
    -Wall
    -Wextra
    -Wno-unused-parameter
)

install(TARGETS wayloom RUNTIME DESTINATION bin)
install(FILES packaging/wayloom.desktop DESTINATION share/applications)
install(FILES resources/wayloom-icon.png DESTINATION share/icons/hicolor/256x256/apps RENAME wayloom.png)

include(CTest)
if(BUILD_TESTING)
    add_executable(wayloom_audio_tests
        tests/test_audio_activity_monitor.cpp
        src/core/AudioActivityMonitor.h
        src/core/AudioActivityMonitor.cpp
        src/core/ConfigManager.h
        src/core/ConfigManager.cpp
    )
    target_include_directories(wayloom_audio_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(wayloom_audio_tests PRIVATE Qt6::Core Qt6::Gui)
    target_compile_options(wayloom_audio_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
    add_test(NAME AudioActivityMonitorTests COMMAND wayloom_audio_tests)
endif()
