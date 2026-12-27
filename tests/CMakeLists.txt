find_package(Qt6 REQUIRED COMPONENTS Test)

function(lanwave_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE lanwave_lib Qt6::Test)
    if(WIN32)   # na Windows-u QtTest ispis ne stiže do ctest-a
        add_test(NAME ${name} COMMAND ${name} -o ${name}.txt,txt)
    else()
        add_test(NAME ${name} COMMAND ${name})
    endif()
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 120)
endfunction()

lanwave_add_test(test_core)
lanwave_add_test(test_network)
lanwave_add_test(test_files)
if(LANWAVE_ENABLE_CALLS)
    lanwave_add_test(test_calls)
endif()
lanwave_add_test(test_hotkey)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test_ui.cpp)
    lanwave_add_test(test_ui)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test_plugins.cpp)
    lanwave_add_test(test_plugins)
    if(TARGET lanwave_plugin_message_logger)
        add_dependencies(test_plugins lanwave_plugin_message_logger lanwave_plugin_currency_converter
                         lanwave_plugin_autoresponder)
    endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET lanwave)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME test_single_instance COMMAND Python3::Interpreter
            "${CMAKE_CURRENT_SOURCE_DIR}/test_single_instance.py" $<TARGET_FILE:lanwave>)
        set_tests_properties(test_single_instance PROPERTIES TIMEOUT 35)
    endif()
endif()
