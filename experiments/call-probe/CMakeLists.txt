# Probni audio poziv računar <-> telefon (WebRTC). Nije deo programa i ne gradi se uz njega.
#   cmake -S experiments/call-probe -B build-probe -G Ninja && cmake --build build-probe && ./build-probe/call-probe
cmake_minimum_required(VERSION 3.21)
project(CallProbe C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Network Multimedia)
find_package(OpenSSL 3.0 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(OPUS REQUIRED IMPORTED_TARGET opus)
pkg_check_modules(APM IMPORTED_TARGET webrtc-audio-processing-1)   # uklanjanje eha; opciono

include(FetchContent)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(NO_WEBSOCKET ON CACHE BOOL "" FORCE)
set(NO_EXAMPLES ON CACHE BOOL "" FORCE)
set(NO_TESTS ON CACHE BOOL "" FORCE)
FetchContent_Declare(libdatachannel
    GIT_REPOSITORY https://github.com/paullouisageneau/libdatachannel.git
    GIT_TAG v0.24.5
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(libdatachannel)

add_executable(call-probe main.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../../src/core/Identity.cpp page.qrc)
set_target_properties(call-probe PROPERTIES AUTORCC ON)
target_compile_definitions(call-probe PRIVATE LANWAVE_VERSION_STR="proba")
target_link_libraries(call-probe PRIVATE Qt6::Core Qt6::Network Qt6::Multimedia OpenSSL::Crypto
    PkgConfig::OPUS LibDataChannel::LibDataChannelStatic)
if(APM_FOUND)
    target_link_libraries(call-probe PRIVATE PkgConfig::APM)
    target_compile_definitions(call-probe PRIVATE HAVE_APM)
endif()
