set(NSKRY_SCROLL_STAGE "${CMAKE_CURRENT_BINARY_DIR}/package")
set(NSKRY_SCROLL_BUNDLE "${CMAKE_SOURCE_DIR}/installer/bundled/nskry-scroll.nskryplugin")

add_library(nskry_scroll SHARED src/nskry_scroll.cpp)
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    set(scroll_settings_res "${CMAKE_CURRENT_BINARY_DIR}/scroll-settings.res")
    add_custom_command(OUTPUT "${scroll_settings_res}"
        COMMAND "${CMAKE_RC_COMPILER}" /nologo /fo "${scroll_settings_res}" "${CMAKE_CURRENT_SOURCE_DIR}/src/scroll_settings.rc"
        DEPENDS src/scroll_settings.rc src/scroll_settings_ids.h
        VERBATIM)
    set_source_files_properties("${scroll_settings_res}" PROPERTIES GENERATED TRUE EXTERNAL_OBJECT TRUE)
    target_sources(nskry_scroll PRIVATE "${scroll_settings_res}")
else()
    target_sources(nskry_scroll PRIVATE src/scroll_settings.rc)
endif()
target_compile_features(nskry_scroll PRIVATE cxx_std_20)
if (MSVC)
    target_compile_options(nskry_scroll PRIVATE /utf-8)
endif()
target_compile_definitions(nskry_scroll PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX NSKRY_PLUGIN_EXPORTS)
target_include_directories(nskry_scroll PRIVATE ${CMAKE_SOURCE_DIR}/sdk)
target_link_libraries(nskry_scroll PRIVATE gdiplus dwmapi gdi32 user32 shcore advapi32 comctl32)
set_target_properties(nskry_scroll PROPERTIES OUTPUT_NAME "nskry-scroll" RUNTIME_OUTPUT_DIRECTORY "${NSKRY_SCROLL_STAGE}")

add_custom_command(OUTPUT "${NSKRY_SCROLL_BUNDLE}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${NSKRY_SCROLL_STAGE}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/manifest.json" "${NSKRY_SCROLL_STAGE}/manifest.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/LICENSE" "${CMAKE_SOURCE_DIR}/COPYING" "${CMAKE_SOURCE_DIR}/PLUGIN_EXCEPTION" "${NSKRY_SCROLL_STAGE}"
    COMMAND ${CMAKE_COMMAND} -E tar cf "${NSKRY_SCROLL_BUNDLE}" --format=zip manifest.json nskry-scroll.dll LICENSE COPYING PLUGIN_EXCEPTION
    DEPENDS nskry_scroll "$<TARGET_FILE:nskry_scroll>" "${CMAKE_CURRENT_SOURCE_DIR}/manifest.json" "${CMAKE_SOURCE_DIR}/LICENSE" "${CMAKE_SOURCE_DIR}/COPYING" "${CMAKE_SOURCE_DIR}/PLUGIN_EXCEPTION"
    WORKING_DIRECTORY "${NSKRY_SCROLL_STAGE}"
    COMMENT "Packaging nskry-scroll.nskryplugin"
    VERBATIM)

add_custom_target(nskry_scroll_package ALL DEPENDS "${NSKRY_SCROLL_BUNDLE}")

if(BUILD_TESTING)
    add_executable(NskryScrollVirtualCursorTests "${CMAKE_SOURCE_DIR}/tests/scroll_virtual_cursor_tests.cpp")
    target_include_directories(NskryScrollVirtualCursorTests PRIVATE "${CMAKE_SOURCE_DIR}/sdk")
    target_compile_definitions(NskryScrollVirtualCursorTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    if(MSVC)
        target_compile_options(NskryScrollVirtualCursorTests PRIVATE /utf-8)
    endif()
    target_link_libraries(NskryScrollVirtualCursorTests PRIVATE user32 gdi32 advapi32 dwmapi)
    add_dependencies(NskryScrollVirtualCursorTests nskry_scroll)
    add_test(NAME NskryScrollVirtualCursorTests COMMAND NskryScrollVirtualCursorTests $<TARGET_FILE:nskry_scroll>)
    set_tests_properties(NskryScrollVirtualCursorTests PROPERTIES TIMEOUT 15 RUN_SERIAL TRUE)
endif()
