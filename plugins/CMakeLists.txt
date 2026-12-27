# C++ plugini (QPluginLoader). Svaki plugin je MODULE biblioteka u <build>/plugins/.
function(lanwave_add_plugin target src_dir)
    file(GLOB _srcs CONFIGURE_DEPENDS ${src_dir}/*.cpp ${src_dir}/*.h)
    add_library(${target} MODULE ${_srcs})
    set_target_properties(${target} PROPERTIES
        AUTOMOC ON
        PREFIX ""
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/plugins
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/plugins)
    target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
    target_link_libraries(${target} PRIVATE Qt6::Core)
    if(WIN32)
        install(TARGETS ${target} RUNTIME DESTINATION plugins LIBRARY DESTINATION plugins)
    else()
        install(TARGETS ${target} LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/lanwave/plugins)
    endif()
endfunction()

lanwave_add_plugin(lanwave_plugin_message_logger     ${CMAKE_CURRENT_SOURCE_DIR}/message_logger)
lanwave_add_plugin(lanwave_plugin_currency_converter ${CMAKE_CURRENT_SOURCE_DIR}/currency_converter)
lanwave_add_plugin(lanwave_plugin_autoresponder      ${CMAKE_CURRENT_SOURCE_DIR}/autoresponder)
