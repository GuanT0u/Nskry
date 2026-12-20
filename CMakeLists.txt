cmake_minimum_required(VERSION 3.24)
project(Nscry LANGUAGES CXX)
# Keep host/test output locations stable when OpenCV sets legacy bin defaults.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

include(CTest)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Windows 10 2004 (build 19041) minimum for programmatic WGC capture
set(CMAKE_SYSTEM_VERSION 10.0.19041.0)

include(cmake/plugin_runtime.cmake)

add_executable(Nscry WIN32
    src/main.cpp
    src/core/command_registry.cpp
    src/core/hotkey_manager.cpp
    src/core/plugin_package_manager.cpp src/core/translation_package_policy.cpp
    src/core/plugin_update_manager.cpp
    src/core/update_task.cpp
    src/core/plugin_update_policy.cpp
    src/core/settings_manager.cpp
    src/core/settings_service.cpp
    src/core/settings_companion.cpp
    src/core/settings_endpoint.cpp
    src/core/settings_protocol.cpp
    src/core/single_instance.cpp
    src/core/image_edit_model.cpp
    src/core/monitor_visibility_controller.cpp
    src/interop/window_enumerator.cpp
    src/capture/d3d_device.cpp
    src/capture/capture_session.cpp
    src/capture/region_stream.cpp
    src/capture/gpu_region_readback.cpp
    src/ui/annotation/annotation_engine.cpp
    src/ui/pip_window.cpp
    src/ui/image_action.cpp
    src/ui/window_visual_style.cpp
    src/ui/pin_window.cpp
    src/ui/long_image_crop_window.cpp
    src/interop/element_hit_test.cpp
    src/ui/floating_image_preview.cpp
    src/ui/precision_loupe.cpp
    src/ui/snap_backdrop.cpp
    src/ui/selection_window.cpp
    src/ui/toolbar_accessibility.cpp
    src/ui/settings/settings_window.cpp
    src/ui/settings/plugin_update_flow.cpp
    src/ui/settings/input_page.cpp src/ui/settings/interaction_page.cpp
    src/update/package_verifier.cpp
    src/update/downloader.cpp
)

set(NSKRY_RESOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/resources")
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    # Track the icon explicitly without Ninja's MSVC header dependency scanner.
    set(NSKRY_ICON_RES "${CMAKE_CURRENT_BINARY_DIR}/nskry-icon.res")
    add_custom_command(OUTPUT "${NSKRY_ICON_RES}"
        COMMAND "${CMAKE_RC_COMPILER}" /nologo /fo "${NSKRY_ICON_RES}" "${NSKRY_RESOURCES}/nskry.rc"
        DEPENDS "${NSKRY_RESOURCES}/nskry.rc" "${NSKRY_RESOURCES}/resource.h" "${NSKRY_RESOURCES}/nskry.ico"
        VERBATIM)
    set_source_files_properties("${NSKRY_ICON_RES}" PROPERTIES GENERATED TRUE EXTERNAL_OBJECT TRUE)
    target_sources(Nscry PRIVATE "${NSKRY_ICON_RES}")
else()
    target_sources(Nscry PRIVATE "${NSKRY_RESOURCES}/nskry.rc")
endif()

target_include_directories(Nscry PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src sdk)

target_compile_definitions(Nscry PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    WINRT_LEAN_AND_MEAN
    UNICODE
    _UNICODE
)

if (MSVC)
    target_compile_options(Nscry PRIVATE /utf-8)
endif()

target_link_libraries(Nscry PRIVATE ole32
    nskry_plugin_runtime
    d3d11
    dxgi
    dwmapi
    windowsapp
    shcore
    msimg32
    gdiplus
    oleacc
    oleaut32
    shlwapi
    d3dcompiler
    comctl32
    advapi32
    winhttp
    bcrypt
)

# Precompiled header
target_precompile_headers(Nscry PRIVATE src/pch.h)

# Official plugins use the same packaged form that Settings and Setup consume.
set(nskry_plugins nskry_scroll nskry_ocr nskry_ocr_provider nskry_record nskry_translate nskry_qr nskry_editor)
foreach(plugin IN LISTS nskry_plugins)
    string(REPLACE "_" "-" directory "${plugin}")
    add_subdirectory("plugins/${directory}")
endforeach()
foreach(plugin IN LISTS nskry_plugins)
    nskry_check_plugin_boundary(${plugin})
endforeach()

if (BUILD_TESTING)
    add_executable(NskryScrollStitchTests tests/scroll_stitch_tests.cpp)
    target_include_directories(NskryScrollStitchTests PRIVATE plugins/nskry-scroll/src)
    add_test(NAME NskryScrollStitchTests COMMAND NskryScrollStitchTests)
    add_executable(NskryTranslationPolicyTests tests/translation_policy_tests.cpp)
    target_include_directories(NskryTranslationPolicyTests PRIVATE plugins/nskry-translate/src sdk)
    if(MSVC)
        target_compile_options(NskryTranslationPolicyTests PRIVATE /utf-8)
    endif()
    add_test(NAME NskryTranslationPolicyTests COMMAND NskryTranslationPolicyTests)
    add_executable(NskryGpuReadbackTests tests/gpu_readback_tests.cpp src/capture/gpu_region_readback.cpp
        src/capture/d3d_device.cpp)
    target_include_directories(NskryGpuReadbackTests PRIVATE src)
    target_compile_definitions(NskryGpuReadbackTests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(NskryGpuReadbackTests PRIVATE d3d11 dxgi d3dcompiler windowsapp psapi)
    add_test(NAME NskryGpuReadbackTests COMMAND NskryGpuReadbackTests)
    set_tests_properties(NskryGpuReadbackTests PROPERTIES TIMEOUT 20)
    add_executable(NskrySingleInstanceTests tests/single_instance_tests.cpp src/core/single_instance.cpp)
    target_include_directories(NskrySingleInstanceTests PRIVATE src)
    target_compile_definitions(NskrySingleInstanceTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(NskrySingleInstanceTests PRIVATE advapi32)
    add_dependencies(NskrySingleInstanceTests Nscry)
    add_test(NAME NskrySingleInstanceTests COMMAND NskrySingleInstanceTests $<TARGET_FILE:Nscry>)
    set_tests_properties(NskrySingleInstanceTests PROPERTIES TIMEOUT 20)
    add_executable(NskryRecordPolicyTests tests/record_policy_tests.cpp)
    target_include_directories(NskryRecordPolicyTests PRIVATE plugins/nskry-record/src)
    add_test(NAME NskryRecordPolicyTests COMMAND NskryRecordPolicyTests)
    add_executable(NskryUpdateTaskTests tests/update_task_tests.cpp src/core/update_task.cpp src/update/downloader.cpp)
    target_include_directories(NskryUpdateTaskTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src sdk)
    target_compile_definitions(NskryUpdateTaskTests PRIVATE NOMINMAX UNICODE _UNICODE WIN32_LEAN_AND_MEAN WINRT_LEAN_AND_MEAN)
    target_link_libraries(NskryUpdateTaskTests PRIVATE user32 winhttp bcrypt ws2_32)
    if(MSVC)
        target_compile_options(NskryUpdateTaskTests PRIVATE /utf-8)
    endif()
    add_test(NAME NskryUpdateTaskTests COMMAND NskryUpdateTaskTests)
    set_tests_properties(NskryUpdateTaskTests PROPERTIES TIMEOUT 20)
    add_executable(NskryInputSettingsTests tests/input_settings_tests.cpp src/core/hotkey_manager.cpp
        src/core/settings_manager.cpp src/core/settings_service.cpp src/core/settings_client.cpp
        src/core/settings_companion.cpp src/core/settings_endpoint.cpp src/core/settings_protocol.cpp)
    target_include_directories(NskryInputSettingsTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src sdk)
    target_compile_definitions(NskryInputSettingsTests PRIVATE NOMINMAX UNICODE _UNICODE WIN32_LEAN_AND_MEAN WINRT_LEAN_AND_MEAN)
    target_link_libraries(NskryInputSettingsTests PRIVATE user32 ole32 advapi32 nskry_json)
    if(MSVC)
        target_compile_options(NskryInputSettingsTests PRIVATE /utf-8)
    endif()
    add_test(NAME NskryInputSettingsTests COMMAND NskryInputSettingsTests)
    set_tests_properties(NskryInputSettingsTests PROPERTIES TIMEOUT 15)
    add_executable(NskryMonitorFrameTests src/capture/gpu_region_readback.cpp tests/monitor_frame_tests.cpp
        src/capture/d3d_device.cpp src/capture/capture_session.cpp src/ui/floating_image_preview.cpp src/ui/pip_window.cpp src/ui/window_visual_style.cpp
        src/ui/image_action.cpp src/ui/annotation/annotation_engine.cpp src/ui/toolbar_accessibility.cpp
        src/core/settings_manager.cpp)
    target_link_libraries(NskryMonitorFrameTests PRIVATE nskry_json)
    target_include_directories(NskryMonitorFrameTests PRIVATE src sdk)
    target_compile_definitions(NskryMonitorFrameTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINRT_LEAN_AND_MEAN)
    if (MSVC)
        target_compile_options(NskryMonitorFrameTests PRIVATE /utf-8)
    endif()
    target_link_libraries(NskryMonitorFrameTests PRIVATE d3d11 dxgi windowsapp dwmapi d3dcompiler user32 gdi32
        msimg32 gdiplus comctl32 comdlg32 shell32 oleacc oleaut32)
    add_test(NAME NskryMonitorFrameTests COMMAND NskryMonitorFrameTests)
    set_tests_properties(NskryMonitorFrameTests PROPERTIES TIMEOUT 30 RUN_SERIAL TRUE)
    # Opt-in desktop probe. Requires the tray instance slot and briefly opens the selection overlay.
    add_executable(NskryTrayPipProbe EXCLUDE_FROM_ALL tests/tray_pip_probe.cpp)
    target_compile_definitions(NskryTrayPipProbe PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(NskryTrayPipProbe PRIVATE user32 psapi)
    add_dependencies(NskryTrayPipProbe Nscry)
    add_executable(NskryResourceFeatureTests tests/resource_feature_tests.cpp src/core/image_edit_model.cpp)
    target_include_directories(NskryResourceFeatureTests PRIVATE src)
    target_compile_definitions(NskryResourceFeatureTests PRIVATE NOMINMAX UNICODE _UNICODE)
    add_test(NAME NskryResourceFeatureTests COMMAND NskryResourceFeatureTests)
    add_executable(NskryOcrWireTests tests/ocr_wire_ctc_tests.cpp)
    target_link_libraries(NskryOcrWireTests PRIVATE nskry_ocr_wire)
    if (MSVC)
        target_compile_options(NskryOcrWireTests PRIVATE /utf-8)
    endif()
    add_test(NAME NskryOcrWireTests COMMAND NskryOcrWireTests)
    add_executable(NskryOcrFakeWorker tests/ocr_fake_worker.cpp)
    target_compile_definitions(NskryOcrFakeWorker PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    add_executable(NskryOcrProcessFailureTests tests/ocr_process_failure_tests.cpp)
    add_dependencies(NskryOcrProcessFailureTests NskryOcrFakeWorker)
    target_link_libraries(NskryOcrProcessFailureTests PRIVATE nskry_ocr_process)
    target_link_libraries(NskryOcrProcessFailureTests PRIVATE nskry_ocr_wire gdi32 user32)
    add_test(NAME NskryOcrProcessFailureTests COMMAND NskryOcrProcessFailureTests $<TARGET_FILE:NskryOcrFakeWorker>)
    set_tests_properties(NskryOcrProcessFailureTests PROPERTIES TIMEOUT 15)
    if (NSKRY_OCR_MODEL_ENGINE)
        add_executable(NskryOcrModelTests tests/ocr_model_tests.cpp)
        target_link_libraries(NskryOcrModelTests PRIVATE nskry_json)
        target_link_libraries(NskryOcrModelTests PRIVATE nskry_ocr_process)
        target_include_directories(NskryOcrModelTests PRIVATE src)
        target_link_libraries(NskryOcrModelTests PRIVATE nskry_ocr_wire gdiplus gdi32 user32)
        if (MSVC)
            target_compile_options(NskryOcrModelTests PRIVATE /utf-8)
        endif()
        add_dependencies(NskryOcrModelTests nskry_ocr_worker nskry_ocr_assets)
        add_test(NAME NskryOcrModelExplorer COMMAND NskryOcrModelTests $<TARGET_FILE:nskry_ocr_worker>
            "${CMAKE_SOURCE_DIR}/tests/ocr/fixtures/explorer_dark_zh.png" --regions
            "${CMAKE_SOURCE_DIR}/tests/ocr/fixtures/explorer_dark_zh.regions.json" 1 "${CMAKE_BINARY_DIR}/ocr_model_explorer_test.json")
        add_test(NAME NskryOcrModelParagraph COMMAND NskryOcrModelTests $<TARGET_FILE:nskry_ocr_worker>
            "${CMAKE_SOURCE_DIR}/tests/ocr/fixtures/paragraph_dark_zh.png" --content
            "${CMAKE_SOURCE_DIR}/tests/ocr/fixtures/paragraph_dark_zh.expected.txt" 1 "${CMAKE_BINARY_DIR}/ocr_model_paragraph_test.json")
        set_tests_properties(NskryOcrModelExplorer NskryOcrModelParagraph PROPERTIES TIMEOUT 30)
    endif()
    # Opt-in diagnostic matrix; never runs as part of normal build/CTest.
    add_executable(NskryOcrNativeProbe EXCLUDE_FROM_ALL tests/ocr_native_probe.cpp)
    target_compile_definitions(NskryOcrNativeProbe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_link_libraries(NskryOcrNativeProbe PRIVATE gdiplus windowsapp)
    if (MSVC)
        target_compile_options(NskryOcrNativeProbe PRIVATE /utf-8)
    endif()

    add_executable(NskryCoreTests
        tests/json_manifest_tests.cpp
        src/core/plugin_update_policy.cpp
    )
    target_link_libraries(NskryCoreTests PRIVATE nskry_plugin_metadata)
    target_include_directories(NskryCoreTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src sdk)
    target_compile_definitions(NskryCoreTests PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        WINRT_LEAN_AND_MEAN
        UNICODE
        _UNICODE
    )
    if (MSVC)
        target_compile_options(NskryCoreTests PRIVATE /utf-8)
    endif()
    add_test(NAME NskryCoreTests COMMAND NskryCoreTests)
    target_link_libraries(NskryCoreTests PRIVATE winhttp)
    add_executable(NskryHostPluginUiTests tests/host_plugin_ui_tests.cpp
        src/core/update_task.cpp
        src/ui/settings/settings_window.cpp src/ui/long_image_crop_window.cpp
        src/ui/settings/plugin_update_flow.cpp
        src/ui/settings/input_page.cpp src/ui/settings/interaction_page.cpp
        src/core/image_edit_model.cpp
        src/ui/window_visual_style.cpp src/core/monitor_visibility_controller.cpp src/core/settings_manager.cpp
        src/interop/element_hit_test.cpp src/ui/precision_loupe.cpp src/ui/image_action.cpp src/core/plugin_update_policy.cpp
        src/ui/selection_window.cpp src/ui/snap_backdrop.cpp src/ui/floating_image_preview.cpp src/ui/pin_window.cpp
        src/ui/toolbar_accessibility.cpp src/ui/annotation/annotation_engine.cpp src/interop/window_enumerator.cpp)
    if(NSKRY_ICON_RES)
        target_sources(NskryHostPluginUiTests PRIVATE "${NSKRY_ICON_RES}")
    else()
        target_sources(NskryHostPluginUiTests PRIVATE "${NSKRY_RESOURCES}/nskry.rc")
    endif()
    target_link_libraries(NskryHostPluginUiTests PRIVATE nskry_plugin_metadata)
    target_include_directories(NskryHostPluginUiTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src sdk)
    target_compile_definitions(NskryHostPluginUiTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINRT_LEAN_AND_MEAN)
    if (MSVC)
        target_compile_options(NskryHostPluginUiTests PRIVATE /utf-8)
    endif()
    target_link_libraries(NskryHostPluginUiTests PRIVATE ole32 oleacc oleaut32 user32 gdi32 msimg32 comctl32 comdlg32 shell32 winhttp gdiplus dwmapi)
    add_test(NAME NskryHostPluginUiTests COMMAND NskryHostPluginUiTests)
    set_tests_properties(NskryHostPluginUiTests PROPERTIES TIMEOUT 45 RUN_SERIAL TRUE)
    add_library(NskryPluginRuntimeFixture SHARED tests/plugin_runtime_fixture.cpp)
    target_include_directories(NskryPluginRuntimeFixture PRIVATE sdk)
    add_library(NskryPluginInputV2Fixture SHARED tests/plugin_runtime_fixture.cpp)
    target_include_directories(NskryPluginInputV2Fixture PRIVATE sdk)
    target_compile_definitions(NskryPluginInputV2Fixture PRIVATE NSKRY_TEST_INPUT_V2)
    add_library(NskryPluginLegacyInputFixture SHARED tests/plugin_runtime_fixture.cpp)
    target_include_directories(NskryPluginLegacyInputFixture PRIVATE sdk)
    target_compile_definitions(NskryPluginLegacyInputFixture PRIVATE NSKRY_TEST_NO_INPUT NSKRY_TEST_NO_TEXT)
    if (MSVC)
        target_compile_options(NskryPluginRuntimeFixture PRIVATE /utf-8)
        target_compile_options(NskryPluginInputV2Fixture PRIVATE /utf-8)
        target_compile_options(NskryPluginLegacyInputFixture PRIVATE /utf-8)
    endif()
    add_executable(NskryPluginRuntimeTests tests/plugin_runtime_tests.cpp)
    target_link_libraries(NskryPluginRuntimeTests PRIVATE nskry_plugin_runtime)
    target_include_directories(NskryPluginRuntimeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src sdk)
    target_compile_definitions(NskryPluginRuntimeTests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN WINRT_LEAN_AND_MEAN)
    if (MSVC)
        target_compile_options(NskryPluginRuntimeTests PRIVATE /utf-8)
    endif()
    add_dependencies(NskryPluginRuntimeTests NskryPluginRuntimeFixture)
    add_library(NskryTextClientFixture SHARED tests/plugin_runtime_fixture.cpp)
    target_include_directories(NskryTextClientFixture PRIVATE sdk)
    target_compile_definitions(NskryTextClientFixture PRIVATE NSKRY_TEST_TEXT_CLIENT)
    add_executable(NskryTextTranslationRuntimeTests tests/text_translation_runtime_tests.cpp)
    target_link_libraries(NskryTextTranslationRuntimeTests PRIVATE nskry_plugin_runtime)
    target_include_directories(NskryTextTranslationRuntimeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src sdk)
    target_compile_definitions(NskryTextTranslationRuntimeTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINRT_LEAN_AND_MEAN)
    if(MSVC)
        target_compile_options(NskryTextClientFixture PRIVATE /utf-8)
        target_compile_options(NskryTextTranslationRuntimeTests PRIVATE /utf-8)
    endif()
    add_dependencies(NskryTextTranslationRuntimeTests NskryPluginRuntimeFixture NskryTextClientFixture NskryPluginLegacyInputFixture)
    add_test(NAME NskryTextTranslationRuntimeTests COMMAND NskryTextTranslationRuntimeTests
        $<TARGET_FILE:NskryPluginRuntimeFixture> $<TARGET_FILE:NskryTextClientFixture>
        $<TARGET_FILE:NskryPluginLegacyInputFixture> "${CMAKE_BINARY_DIR}")
    set_tests_properties(NskryTextTranslationRuntimeTests PROPERTIES TIMEOUT 15)
    add_executable(NskryImageRecognitionRuntimeTests tests/image_recognition_runtime_tests.cpp)
    target_link_libraries(NskryImageRecognitionRuntimeTests PRIVATE nskry_plugin_runtime)
    target_include_directories(NskryImageRecognitionRuntimeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src sdk)
    target_compile_definitions(NskryImageRecognitionRuntimeTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINRT_LEAN_AND_MEAN)
    if(MSVC)
        target_compile_options(NskryImageRecognitionRuntimeTests PRIVATE /utf-8)
    endif()
    add_dependencies(NskryImageRecognitionRuntimeTests NskryPluginRuntimeFixture NskryTextClientFixture NskryPluginLegacyInputFixture)
    add_test(NAME NskryImageRecognitionRuntimeTests COMMAND NskryImageRecognitionRuntimeTests
        $<TARGET_FILE:NskryPluginRuntimeFixture> $<TARGET_FILE:NskryTextClientFixture>
        $<TARGET_FILE:NskryPluginLegacyInputFixture> "${CMAKE_BINARY_DIR}")
    set_tests_properties(NskryImageRecognitionRuntimeTests PROPERTIES TIMEOUT 15)
    set(update_fixture_dir "${CMAKE_BINARY_DIR}/update-fixture")
    file(MAKE_DIRECTORY "${update_fixture_dir}")
    configure_file(tests/update_package_fixture.json "${update_fixture_dir}/manifest.json" COPYONLY)
    add_custom_command(OUTPUT "${update_fixture_dir}/fixture.nskryplugin"
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:NskryPluginRuntimeFixture> "${update_fixture_dir}/fixture.dll"
        COMMAND ${CMAKE_COMMAND} -E tar cf fixture.nskryplugin --format=zip manifest.json fixture.dll
        WORKING_DIRECTORY "${update_fixture_dir}"
        DEPENDS NskryPluginRuntimeFixture "${update_fixture_dir}/manifest.json")
    add_custom_target(NskryUpdatePackageFixture DEPENDS "${update_fixture_dir}/fixture.nskryplugin")
    add_executable(NskryUpdateBackendTests tests/update_backend_tests.cpp
        src/core/plugin_update_manager.cpp src/core/plugin_package_manager.cpp src/core/translation_package_policy.cpp src/core/plugin_update_policy.cpp
        src/update/package_verifier.cpp src/update/downloader.cpp)
    target_link_libraries(NskryUpdateBackendTests PRIVATE nskry_plugin_metadata)
    target_include_directories(NskryUpdateBackendTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src sdk)
    target_compile_definitions(NskryUpdateBackendTests PRIVATE NOMINMAX UNICODE _UNICODE WIN32_LEAN_AND_MEAN WINRT_LEAN_AND_MEAN)
    target_link_libraries(NskryUpdateBackendTests PRIVATE user32 winhttp bcrypt)
    if(MSVC)
        target_compile_options(NskryUpdateBackendTests PRIVATE /utf-8)
    endif()
    add_dependencies(NskryUpdateBackendTests NskryUpdatePackageFixture)
    add_test(NAME NskryUpdateBackendTests COMMAND NskryUpdateBackendTests "${update_fixture_dir}/fixture.nskryplugin" "${CMAKE_BINARY_DIR}")
    set_tests_properties(NskryUpdateBackendTests PROPERTIES TIMEOUT 20)
    set(ocr_bundle_dir "${CMAKE_SOURCE_DIR}/installer/bundled")
    set(translation_fixture_dir "${CMAKE_BINARY_DIR}/plugins/nskry-translate/package")
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/translation-package-fixture.nskryplugin"
        COMMAND ${CMAKE_COMMAND} -E tar cf "${CMAKE_BINARY_DIR}/translation-package-fixture.nskryplugin"
            --format=zip manifest.json nskry-translate.dll
        WORKING_DIRECTORY "${translation_fixture_dir}"
        DEPENDS nskry_translate "$<TARGET_FILE:nskry_translate>" plugins/nskry-translate/manifest.json
        VERBATIM)
    add_custom_target(NskryTranslationPackageFixture DEPENDS "${CMAKE_BINARY_DIR}/translation-package-fixture.nskryplugin")
    add_dependencies(NskryUpdateBackendTests nskry_ocr_package nskry_ocr_provider_package NskryTranslationPackageFixture)
    add_test(NAME NskryOcrPackageLifecycle COMMAND NskryUpdateBackendTests
        "${ocr_bundle_dir}/nskry-ocr.nskryplugin" "${CMAKE_BINARY_DIR}"
        "${ocr_bundle_dir}/nskry-ocr-provider.nskryplugin" "${CMAKE_BINARY_DIR}/translation-package-fixture.nskryplugin")
    set_tests_properties(NskryOcrPackageLifecycle PROPERTIES TIMEOUT 40)
    add_dependencies(NskryPluginRuntimeTests NskryPluginInputV2Fixture NskryPluginLegacyInputFixture)
    add_test(NAME NskryPluginRuntimeTests COMMAND NskryPluginRuntimeTests $<TARGET_FILE:NskryPluginRuntimeFixture> "${CMAKE_BINARY_DIR}")
    add_test(NAME NskryPluginInputV2Tests COMMAND NskryPluginRuntimeTests $<TARGET_FILE:NskryPluginInputV2Fixture> "${CMAKE_BINARY_DIR}" v2)
    add_test(NAME NskryPluginLegacyInputTests COMMAND NskryPluginRuntimeTests $<TARGET_FILE:NskryPluginLegacyInputFixture> "${CMAKE_BINARY_DIR}" legacy)

    add_executable(NskryOcrSmokeTests tests/ocr_plugin_smoke.cpp)
    target_include_directories(NskryOcrSmokeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/sdk)
    target_compile_definitions(NskryOcrSmokeTests PRIVATE
        WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    if (MSVC)
        target_compile_options(NskryOcrSmokeTests PRIVATE /utf-8)
    endif()
    target_link_libraries(NskryOcrSmokeTests PRIVATE gdi32 user32 gdiplus)
    add_dependencies(NskryOcrSmokeTests nskry_ocr nskry_ocr_provider_package)
    add_test(NAME NskryOcrSmokeTests
        COMMAND NskryOcrSmokeTests $<TARGET_FILE:nskry_ocr>)
    set_tests_properties(NskryOcrSmokeTests PROPERTIES TIMEOUT 25)
    add_test(NAME NskryOcrFastSmoke
        COMMAND NskryOcrSmokeTests $<TARGET_FILE:nskry_ocr>)
    set_tests_properties(NskryOcrFastSmoke PROPERTIES TIMEOUT 25 ENVIRONMENT "NSKRY_OCR_ENGINE=fast")
    if (NSKRY_OCR_MODEL_ENGINE)
        add_test(NAME NskryOcrWorkflow COMMAND NskryOcrSmokeTests $<TARGET_FILE:nskry_ocr> --workflow)
        set_tests_properties(NskryOcrWorkflow PROPERTIES TIMEOUT 90)
    endif()
    add_test(NAME NskryOcrExplorerFixture
        COMMAND NskryOcrSmokeTests $<TARGET_FILE:nskry_ocr> --fixture
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/ocr/fixtures/explorer_dark_zh.png" 1)
    set_tests_properties(NskryOcrExplorerFixture PROPERTIES TIMEOUT 25)

    add_executable(NskryOcrArbitrationTests tests/ocr_arbitration_tests.cpp)
    target_link_libraries(NskryOcrArbitrationTests PRIVATE nskry_ocr_arbitration)
    target_compile_definitions(NskryOcrArbitrationTests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    if (MSVC)
        target_compile_options(NskryOcrArbitrationTests PRIVATE /utf-8)
    endif()
    add_test(NAME NskryOcrArbitrationTests COMMAND NskryOcrArbitrationTests)
endif()
