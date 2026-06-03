cmake_minimum_required(VERSION 3.18)
project(qt_session_demo LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(PkgConfig REQUIRED)
pkg_check_modules(AVCODEC REQUIRED IMPORTED_TARGET libavcodec)
pkg_check_modules(AVUTIL REQUIRED IMPORTED_TARGET libavutil)
pkg_check_modules(SWSCALE REQUIRED IMPORTED_TARGET libswscale)

set(SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "PulseLink SDK root")
set(PULSELINK_LIB_DIR "${SDK_ROOT}/sdk/build/mac-arm64" CACHE PATH "Directory containing libpulselink.dylib")
if(EXISTS "${SDK_ROOT}/include/pulselink/pulselink.h")
    set(PULSELINK_INCLUDE_DIR "${SDK_ROOT}/include")
else()
    set(PULSELINK_INCLUDE_DIR "${SDK_ROOT}/sdk/include")
endif()

add_executable(qt_session_demo main.cpp)
target_include_directories(qt_session_demo PRIVATE "${PULSELINK_INCLUDE_DIR}")
target_link_directories(qt_session_demo PRIVATE "${PULSELINK_LIB_DIR}")
target_link_libraries(qt_session_demo PRIVATE
    Qt6::Widgets
    pulselink
    PkgConfig::AVCODEC
    PkgConfig::AVUTIL
    PkgConfig::SWSCALE
)

if(APPLE)
    set_target_properties(qt_session_demo PROPERTIES
        BUILD_RPATH "${PULSELINK_LIB_DIR}"
        INSTALL_RPATH "@executable_path"
    )
endif()
