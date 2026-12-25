cmake_minimum_required(VERSION 3.21)

project(es3c28p-gui VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Network)

set(ES3C28P_GUI_SOURCES
    src/MainWindow.hpp
    src/MainWindow.cpp
    src/CollapsibleCard.hpp
    src/CollapsibleCard.cpp
    src/AudioDock.hpp
    src/AudioDock.cpp
    src/AudioState.hpp
    src/LiveAudio.hpp
    src/LiveAudio.cpp
    src/LiveAudioRate.hpp
    src/WavHeader.hpp
    src/Theme.hpp
    src/Theme.cpp
    src/WireOverlay.hpp
    src/WireOverlay.cpp
    src/LogSave.hpp
    src/LogStyle.hpp
    src/Macros.hpp
    src/BatteryDock.hpp
    src/BatteryDock.cpp
    src/BatteryState.hpp
    src/LedDock.hpp
    src/LedDock.cpp
    src/LedState.hpp
    src/RadioDock.hpp
    src/RadioDock.cpp
    src/RadioState.hpp
    src/SdCardDock.hpp
    src/SdCardDock.cpp
    src/SdCardState.hpp
    src/DisplayCanvas.hpp
    src/DisplayCanvas.cpp
    src/EmuControlClient.hpp
    src/EmuControlClient.cpp
    src/EmuUartClient.hpp
    src/EmuUartClient.cpp
    src/EmuProcess.hpp
    src/EmuProcess.cpp
    src/EmuProcessCommand.hpp
    src/EmuProcessCommand.cpp
    src/FirmwareLibrary.hpp
    src/FirmwareLibrary.cpp
    src/FirmwareDialog.hpp
    src/FirmwareDialog.cpp
    src/FrameStore.hpp
    src/FrameStore.cpp
    src/RenderPoll.hpp
    src/RunFiles.hpp
    src/Settings.hpp
    src/Settings.cpp
)

qt_add_executable(es3c28p-gui
    src/main.cpp
    ${ES3C28P_GUI_SOURCES}
)

target_include_directories(es3c28p-gui PRIVATE src)
target_link_libraries(es3c28p-gui PRIVATE Qt6::Widgets Qt6::Network)

set_target_properties(es3c28p-gui PROPERTIES WIN32_EXECUTABLE TRUE)

qt_add_executable(es3c28p-gui-tests
    tests/es3c28p-gui-tests.cpp
    src/EmuControlClient.hpp
    src/EmuControlClient.cpp
    src/EmuProcessCommand.hpp
    src/EmuProcessCommand.cpp
    src/FirmwareLibrary.hpp
    src/FirmwareLibrary.cpp
    src/FrameStore.hpp
    src/FrameStore.cpp
    src/RenderPoll.hpp
    src/Settings.hpp
    src/Settings.cpp
)

target_include_directories(es3c28p-gui-tests PRIVATE src)
target_link_libraries(es3c28p-gui-tests PRIVATE Qt6::Gui Qt6::Network)

set_target_properties(es3c28p-gui-tests PROPERTIES WIN32_EXECUTABLE FALSE)

qt_add_executable(es3c28p-gui-smoke
    tests/es3c28p-gui-smoke.cpp
    ${ES3C28P_GUI_SOURCES}
)

target_include_directories(es3c28p-gui-smoke PRIVATE src)
target_link_libraries(es3c28p-gui-smoke PRIVATE Qt6::Widgets Qt6::Network)

if(WIN32)
    target_link_libraries(es3c28p-gui PRIVATE winmm)
    target_link_libraries(es3c28p-gui-smoke PRIVATE winmm)
endif()

set_target_properties(es3c28p-gui-smoke PROPERTIES WIN32_EXECUTABLE FALSE)

if(MSVC)
    target_compile_options(es3c28p-gui PRIVATE /W4 /permissive- /utf-8)
    target_compile_options(es3c28p-gui-tests PRIVATE /W4 /permissive- /utf-8)
    target_compile_options(es3c28p-gui-smoke PRIVATE /W4 /permissive- /utf-8)
endif()
