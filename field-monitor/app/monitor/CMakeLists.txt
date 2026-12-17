cmake_minimum_required(VERSION 3.16)
project(yi-monitor LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network OpenGL)
find_package(PkgConfig REQUIRED)
pkg_check_modules(TURBOJPEG REQUIRED libturbojpeg)

add_executable(yi-monitor
    main.cpp
    StreamReceiver.h
    StreamReceiver.cpp
    MonitorWindow.h
    MonitorWindow.cpp
    Ui.h
    Crops.h
    Settings.h
    Haptics.h
    Haptics.cpp
    Splash.h
    Splash.cpp
    Ui.cpp
    CameraControl.h
    Network.h
    Network.cpp
    CameraControl.cpp
    UsageLog.h
    UsageLog.cpp
)

target_link_libraries(yi-monitor PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::OpenGL
    ${TURBOJPEG_LIBRARIES}
)
target_include_directories(yi-monitor PRIVATE ${TURBOJPEG_INCLUDE_DIRS})
