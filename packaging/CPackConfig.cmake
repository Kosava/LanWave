# CPack konfiguracija. Koristi se iz glavnog CMakeLists.txt (include ... OPTIONAL).
#
#   Windows:  cmake --build build --config Release && cd build && cpack -G NSIS
#             -> LanWave-<verzija>-win64.exe (NSIS instaler)
#   Linux:    (opciono) cpack -G TGZ  ili koristi packaging/arch/PKGBUILD

set(CPACK_PACKAGE_NAME "LanWave")
set(CPACK_PACKAGE_VENDOR "LanWave")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "LanWave - LAN/network chat")
set(CPACK_PACKAGE_DESCRIPTION
    "LAN/mrežni chat za lokalnu mrežu: P2P otkrivanje u mreži ili dedicated server, privatni razgovori, slanje fajlova/slika/glasovnih poruka, teme, 19 jezika i C++ plugini.")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "LanWave")
set(CPACK_PACKAGE_CHECKSUM SHA256)

if(EXISTS ${CMAKE_SOURCE_DIR}/LICENSE)
    set(CPACK_RESOURCE_FILE_LICENSE ${CMAKE_SOURCE_DIR}/LICENSE)
endif()

if(WIN32)
    set(CPACK_GENERATOR "NSIS")
    set(CPACK_PACKAGE_FILE_NAME "LanWave-${PROJECT_VERSION}-win64")

    # Instalacioni folder: C:\Program Files\LanWave
    set(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")
    set(CPACK_NSIS_DISPLAY_NAME "LanWave")
    set(CPACK_NSIS_PACKAGE_NAME "LanWave ${PROJECT_VERSION}")
    set(CPACK_NSIS_EXECUTABLES_DIRECTORY ".")
    set(CPACK_PACKAGE_EXECUTABLES "lanwave" "LanWave")
    set(CPACK_CREATE_DESKTOP_LINKS "lanwave")
    set(CPACK_NSIS_INSTALLED_ICON_NAME "lanwave.exe")
    set(CPACK_NSIS_MUI_ICON "${CMAKE_SOURCE_DIR}/packaging/windows/lanwave.ico")
    set(CPACK_NSIS_MUI_UNIICON "${CMAKE_SOURCE_DIR}/packaging/windows/lanwave.ico")
    set(CPACK_NSIS_MODIFY_PATH OFF)
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
    set(CPACK_NSIS_MUI_FINISHPAGE_RUN "lanwave.exe")

    # Windows Firewall: dozvoli dolazni saobraćaj (P2P otkrivanje UDP 53000, TCP 53001/53002,
    # server 53010/53011) samo na privatnim mrežama; uklanja se pri deinstalaciji.
    # Bez navodnika u komandama: CPack ih pri generisanju project.nsi pokvari.
    set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS
        "ExecWait 'netsh advfirewall firewall add rule name=LanWave-UDP dir=in action=allow protocol=UDP localport=53000 profile=private'\n    ExecWait 'netsh advfirewall firewall add rule name=LanWave-TCP dir=in action=allow protocol=TCP localport=53001-53002,53010-53011 profile=private'")
    set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS
        "ExecWait 'netsh advfirewall firewall delete rule name=LanWave-UDP'\n    ExecWait 'netsh advfirewall firewall delete rule name=LanWave-TCP'")
else()
    set(CPACK_GENERATOR "TGZ")
    set(CPACK_PACKAGE_FILE_NAME "LanWave-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}")
endif()

include(CPack)
