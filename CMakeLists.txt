cmake_minimum_required(VERSION 3.24)
project(LLMStudio VERSION 0.2.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_options(/utf-8)
endif()
# A kit or toolchain selected by CMake takes precedence over shell discovery.
set(studio_qt_hints)
if(APPLE AND NOT Qt6_DIR AND NOT Qt6_ROOT AND NOT CMAKE_PREFIX_PATH)
    if(DEFINED ENV{QT_ROOT})
        list(APPEND studio_qt_hints "$ENV{QT_ROOT}")
    else()
        find_program(studio_qtpaths NAMES qtpaths6 qtpaths NO_CACHE)
        if(studio_qtpaths)
            execute_process(COMMAND "${studio_qtpaths}" --query QT_INSTALL_PREFIX
                OUTPUT_VARIABLE qt_prefix OUTPUT_STRIP_TRAILING_WHITESPACE)
            list(APPEND studio_qt_hints "${qt_prefix}")
        endif()
    endif()
endif()
find_package(Qt6 CONFIG REQUIRED COMPONENTS Pdf Sql Quick QuickControls2 Network Concurrent HINTS ${studio_qt_hints})
if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    link_libraries("-framework IOKit")
elseif(WIN32)
    link_libraries(PowrProf Setupapi)
endif()
qt_standard_project_setup()
file(GLOB_RECURSE views RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS qml/*.qml resources/icons/*.svg)
list(APPEND views resources/language-recommendations.json resources/image-recommendations.json scripts/image-worker.py scripts/mac-llama.py scripts/update-tool.py scripts/splash-control.py)
set(studio_sources
    src/models/Match.cpp
    src/images/Pictures.cpp src/images/Catalog.cpp src/images/Dependencies.cpp src/images/Adapters.cpp src/images/ImageApi.cpp
    src/ocr/Documents.cpp src/ocr/Export.cpp
    src/core/Workspace.cpp
    src/engine/ChatSession.cpp
    src/core/Data.cpp src/engine/Tools.cpp src/engine/Studio.cpp src/monitor/Monitor.cpp src/monitor/DiskCache.cpp src/monitor/EnergyView.cpp src/monitor/Usage.cpp src/energy/Energy.cpp
    src/models/VersionCache.cpp src/models/Discovery.cpp src/models/Library.cpp src/models/Drafts.cpp src/network/Transfer.cpp)
if(WIN32)
    list(APPEND studio_sources src/engine/LocalBackend.cpp src/engine/LocalInference.cpp src/engine/StudioWindows.cpp)
    set(platform_data src/engine/LocalBackend.cpp)
    list(APPEND views resources/images/Studio.ico scripts/windows-tools.py scripts/windows-strata.py)
endif()
if(APPLE)
    list(APPEND studio_sources src/images/PhotoPicker.mm)
    set_source_files_properties(src/images/PhotoPicker.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
qt_add_executable(studio MACOSX_BUNDLE src/main.cpp ${studio_sources})
if(WIN32)
    enable_language(RC)
    set_target_properties(studio PROPERTIES VERSION ${PROJECT_VERSION})
    target_sources(studio PRIVATE resources/images/Studio.rc)
    target_include_directories(studio PRIVATE resources/images)
endif()
qt_add_resources(studio interface PREFIX "/" FILES ${views})
target_include_directories(studio PRIVATE src)
target_link_libraries(studio PRIVATE Qt6::Pdf Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Concurrent)
set_target_properties(studio PROPERTIES OUTPUT_NAME "LLM Studio"
    MACOSX_BUNDLE_GUI_IDENTIFIER com.local.llmstudio.manager
    MACOSX_BUNDLE_BUNDLE_NAME "LLM Studio" MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
if(APPLE)
    set_source_files_properties(resources/images/Studio.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(studio PRIVATE resources/images/Studio.icns)
    set_target_properties(studio PROPERTIES MACOSX_BUNDLE_ICON_FILE Studio.icns)
elseif(WIN32)
    set_target_properties(studio PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
if(APPLE)
    qt_add_executable(energy_meter src/energy/main.cpp src/energy/Energy.cpp src/energy/MacSensors.cpp src/core/Data.cpp)
    set_target_properties(energy_meter PROPERTIES OUTPUT_NAME "llm-energy" MACOSX_BUNDLE FALSE)
    target_include_directories(energy_meter PRIVATE src)
    target_link_libraries(energy_meter PRIVATE Qt6::Core Qt6::Network "-framework CoreFoundation")
    # The build-tree app can also be opened directly from Finder.
    add_custom_target(studio_meter
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:studio>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:energy_meter>" "$<TARGET_FILE_DIR:studio>/llm-energy"
        DEPENDS energy_meter VERBATIM)
    add_dependencies(studio studio_meter)
    # Deploy a fresh bundle separately from the linker output and installed app.
    set(studio_dist "${CMAKE_CURRENT_BINARY_DIR}/release" CACHE PATH "Packaged macOS application directory")
    set(studio_package "${studio_dist}/LLM Studio.app/Contents/MacOS/LLM Studio")
    set(package_script "${CMAKE_CURRENT_SOURCE_DIR}/scripts/package-macos.sh")
    # Use the tools exported by the same Qt package that supplies the linked libraries.
    set(studio_deploy /bin/sh "${package_script}" "$<TARGET_FILE:Qt6::qtpaths>"
        "$<TARGET_FILE:Qt6::macdeployqt>" "$<TARGET_BUNDLE_DIR:studio>" "$<TARGET_FILE:energy_meter>")
    add_custom_command(OUTPUT "${studio_package}"
        COMMAND ${studio_deploy} "${studio_dist}"
        DEPENDS studio energy_meter "${package_script}" resources/images/Studio.icns
        COMMENT "Deploying and signing LLM Studio.app"
        VERBATIM)
    add_custom_target(macos_app ALL DEPENDS "${studio_package}")
    # cmake --install can follow a build of just the studio target.
    # Deploy into a staging bundle and verify it before replacing the installed app.
    # Redirect only the Release bundle, keeping other install rules under the prefix.
    get_filename_component(studio_bin "${CMAKE_CURRENT_SOURCE_DIR}/../bin" ABSOLUTE)
    string(CONFIGURE [=[
        set(app_dir "${CMAKE_INSTALL_PREFIX}")
        string(TOLOWER "${CMAKE_INSTALL_CONFIG_NAME}" install_config)
        if(install_config STREQUAL "release"
           AND (app_dir STREQUAL "@studio_bin@" OR app_dir STREQUAL "/usr/local"))
            set(app_dir "/Applications")
        endif()
        set(deploy "@studio_deploy@")
        execute_process(COMMAND ${deploy} "$ENV{DESTDIR}${app_dir}"
            COMMAND_ERROR_IS_FATAL ANY)
        list(APPEND CMAKE_INSTALL_MANIFEST_FILES "${app_dir}/LLM Studio.app")
    ]=] studio_install_code @ONLY)
    install(CODE "${studio_install_code}")
else()
    install(TARGETS studio RUNTIME DESTINATION .)
endif()
include(CTest)
if(BUILD_TESTING)
  find_package(Qt6 REQUIRED COMPONENTS Test)
  qt_add_executable(core_tests tests/core_tests.cpp src/core/Workspace.cpp src/core/Data.cpp src/monitor/Usage.cpp src/energy/Energy.cpp ${platform_data})
  target_include_directories(core_tests PRIVATE src)
  target_link_libraries(core_tests PRIVATE Qt6::Test Qt6::Network)
  add_test(NAME core_tests COMMAND core_tests)
  qt_add_executable(chat_tests tests/chat_tests.cpp src/engine/ChatSession.cpp src/core/Data.cpp src/energy/Energy.cpp ${platform_data})
  target_include_directories(chat_tests PRIVATE src)
  target_link_libraries(chat_tests PRIVATE Qt6::Test Qt6::Network Qt6::Gui)
  add_test(NAME chat_tests COMMAND chat_tests)

  if(APPLE)
    qt_add_executable(network_checks tests/network_checks.cpp src/engine/Tools.cpp src/core/Data.cpp src/models/VersionCache.cpp src/models/Discovery.cpp src/models/Library.cpp src/models/Drafts.cpp src/network/Transfer.cpp)
    target_include_directories(network_checks PRIVATE src)
    target_link_libraries(network_checks PRIVATE Qt6::Test Qt6::Network Qt6::Gui Qt6::Concurrent)
  endif()

  qt_add_executable(transfer_test tests/transfer_test.cpp src/core/Data.cpp src/models/VersionCache.cpp src/models/Discovery.cpp src/models/Library.cpp src/models/Drafts.cpp src/network/Transfer.cpp src/energy/Energy.cpp ${platform_data})
  target_include_directories(transfer_test PRIVATE src)
  target_link_libraries(transfer_test PRIVATE Qt6::Test Qt6::Network Qt6::Concurrent)
  add_test(NAME transfer_test COMMAND transfer_test)
  if(WIN32)
    set(ui_test tests/windows_ui_tests.cpp)
  else()
    set(ui_test tests/ui_tests.cpp)
  endif()
  qt_add_executable(ui_tests ${ui_test} ${studio_sources})
  qt_add_resources(ui_tests interface PREFIX "/" FILES ${views})
  target_include_directories(ui_tests PRIVATE src)
  target_link_libraries(ui_tests PRIVATE Qt6::Pdf Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Concurrent Qt6::Test)
  add_test(NAME ui_tests COMMAND ui_tests)
  set_tests_properties(ui_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
endif()

if(APPLE)
    foreach(target studio ui_tests)
        if(TARGET ${target})
            target_link_libraries(${target} PRIVATE "-framework AppKit" "-framework PhotosUI" "-framework ImageIO" "-framework CoreGraphics")
        endif()
    endforeach()
endif()
foreach(target studio energy_meter core_tests chat_tests transfer_test ui_tests)
    if(TARGET ${target})
        target_sources(${target} PRIVATE src/core/History.cpp)
        target_link_libraries(${target} PRIVATE Qt6::Sql)
    endif()
endforeach()
