cmake_minimum_required(VERSION 3.21)

project(LanWave VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

include(GNUInstallDirs)
if(WIN32)
    enable_language(RC)
endif()

option(LANWAVE_BUILD_TESTS "Build unit/integration tests" ON)
option(LANWAVE_BUILD_PLUGINS "Build example plugins" ON)
option(LANWAVE_ENABLE_X11_HOTKEY "Native X11 global hotkey (Linux)" ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Network Multimedia Sql)
find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)

# ----------------------------------------------------------------- X11 hotkey
set(LANWAVE_HAVE_X11 OFF)
if(UNIX AND NOT APPLE AND LANWAVE_ENABLE_X11_HOTKEY)
    find_package(X11)
    if(X11_FOUND)
        set(LANWAVE_HAVE_X11 ON)
    else()
        message(STATUS "libX11 not found - global hotkey disabled on Linux")
    endif()
endif()

# ----------------------------------------------------------------- sources
file(GLOB_RECURSE LANWAVE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/config/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugins/*.cpp)
file(GLOB_RECURSE LANWAVE_HEADERS CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h)

if(NOT LANWAVE_HAVE_X11)
    list(FILTER LANWAVE_SOURCES EXCLUDE REGEX ".*GlobalHotkeyX11\\.cpp$")
endif()

qt_add_resources(LANWAVE_RCC ${CMAKE_CURRENT_SOURCE_DIR}/resources/lanwave.qrc)

add_library(lanwave_lib STATIC ${LANWAVE_SOURCES} ${LANWAVE_HEADERS} ${LANWAVE_RCC})
target_include_directories(lanwave_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(lanwave_lib PUBLIC
    LANWAVE_VERSION_STR="${PROJECT_VERSION}")
target_link_libraries(lanwave_lib PUBLIC
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Multimedia Qt6::Sql
    PRIVATE OpenSSL::Crypto)
if(LANWAVE_HAVE_X11)
    target_compile_definitions(lanwave_lib PUBLIC LANWAVE_HAVE_X11=1)
    target_link_libraries(lanwave_lib PUBLIC X11::X11)
endif()
if(WIN32)
    target_link_libraries(lanwave_lib PUBLIC user32)
endif()
if(MSVC)
    target_compile_options(lanwave_lib PUBLIC /W3 /utf-8)
else()
    target_compile_options(lanwave_lib PUBLIC -Wall -Wextra -Wno-unused-parameter)
endif()

# ----------------------------------------------------------------- executables
set(LANWAVE_WIN_RC "")
if(WIN32)
    set(LANWAVE_WIN_RC ${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/lanwave.rc)
endif()

# Na Windows-u se sve instalira u koren instalacionog foldera (exe + Qt DLL-ovi + plugins/).
if(WIN32)
    set(LANWAVE_BIN_DEST ".")
else()
    set(LANWAVE_BIN_DEST ${CMAKE_INSTALL_BINDIR})
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
    add_executable(lanwave WIN32 src/main.cpp ${LANWAVE_WIN_RC})
    target_link_libraries(lanwave PRIVATE lanwave_lib)
    if(WIN32)
        # rc/windres: relativna putanja ikone (lanwave.ico) se traži u ovom folderu
        target_include_directories(lanwave PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows)
    endif()
    install(TARGETS lanwave RUNTIME DESTINATION ${LANWAVE_BIN_DEST})
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/server_main.cpp)
    add_executable(lanwave-server src/server_main.cpp)
    target_link_libraries(lanwave-server PRIVATE lanwave_lib)
    install(TARGETS lanwave-server RUNTIME DESTINATION ${LANWAVE_BIN_DEST})
endif()

# Windows: windeployqt kopira Qt DLL-ove + platform/multimedia plugine pored exe-a
# u instalacioni folder (izvršava se pri `cmake --install` / `cpack`).
if(WIN32 AND TARGET lanwave)
    get_target_property(_qmake_exe Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_qt_bin_dir "${_qmake_exe}" DIRECTORY)
    find_program(LANWAVE_WINDEPLOYQT windeployqt
        HINTS "${_qt_bin_dir}" "${Qt6_DIR}/../../../bin")
    if(LANWAVE_WINDEPLOYQT)
        install(CODE "
            message(STATUS \"windeployqt: \$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/lanwave.exe\")
            execute_process(
                COMMAND \"${LANWAVE_WINDEPLOYQT}\" --no-translations --no-opengl-sw
                        --no-system-d3d-compiler --compiler-runtime
                        \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/lanwave.exe\"
                RESULT_VARIABLE _wdq_rc)
            if(NOT _wdq_rc EQUAL 0)
                message(FATAL_ERROR \"windeployqt nije uspeo (kod \${_wdq_rc})\")
            endif()
        ")
    else()
        message(WARNING "windeployqt nije pronađen - instaler NEĆE sadržati Qt DLL-ove. "
                        "Dodaj <Qt>/bin u PATH ili podesi CMAKE_PREFIX_PATH.")
    endif()
endif()

# Qt učitava OpenSSL tek pri pokretanju, pa ga windeployqt ne kopira.
if(WIN32)
    file(GLOB LANWAVE_OPENSSL_DLLS "${OPENSSL_INCLUDE_DIR}/../bin/libssl-3*.dll" "${OPENSSL_INCLUDE_DIR}/../bin/libcrypto-3*.dll")
    if(NOT LANWAVE_OPENSSL_DLLS)
        message(WARNING "OpenSSL DLL fajlovi nisu pronađeni - instaler neće moći da uspostavi šifrovane veze.")
    endif()
    install(FILES ${LANWAVE_OPENSSL_DLLS} DESTINATION ${LANWAVE_BIN_DEST})
    # Ni Qt dodatak za OpenSSL windeployqt ne kopira sam.
    install(FILES "${_qt_bin_dir}/../plugins/tls/qopensslbackend.dll" DESTINATION ${LANWAVE_BIN_DEST}/tls)
endif()

# ----------------------------------------------------------------- plugins
if(LANWAVE_BUILD_PLUGINS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/plugins/CMakeLists.txt)
    add_subdirectory(plugins)
endif()

# SDK zaglavlje za pisanje sopstvenih plugina
install(FILES src/plugins/IPlugin.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/lanwave)

# ----------------------------------------------------------------- tests
if(LANWAVE_BUILD_TESTS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt)
    enable_testing()
    add_subdirectory(tests)
endif()

# ----------------------------------------------------------------- install data
if(UNIX AND NOT APPLE)
    install(FILES packaging/linux/lanwave.desktop
            DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES packaging/linux/lanwave.svg
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
    install(FILES README.md LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR} OPTIONAL)
endif()

include(packaging/CPackConfig.cmake OPTIONAL)
