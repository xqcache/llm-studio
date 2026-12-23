add_executable(llms main.cpp Client.cpp Catalog.cpp Engines.cpp ../engine/Tools.cpp)
target_compile_definitions(llms PRIVATE STUDIO_HEADLESS)
set(script_root "${PROJECT_SOURCE_DIR}/scripts")
qt_add_resources(llms cli_scripts PREFIX "/" BASE "${PROJECT_SOURCE_DIR}" FILES
    "${script_root}/windows-tools.py" "${script_root}/update-tool.py" "${script_root}/splash-control.py")
target_link_libraries(llms PRIVATE studio-core)
set_target_properties(llms PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
add_custom_command(TARGET llms POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:llms>"
        "$<TARGET_FILE_DIR:llms>/llm-studio${CMAKE_EXECUTABLE_SUFFIX}" VERBATIM)
if(NOT STUDIO_BUILD_GUI)
    install(TARGETS llms RUNTIME DESTINATION bin)
    install(PROGRAMS "$<TARGET_FILE_DIR:llms>/llm-studio${CMAKE_EXECUTABLE_SUFFIX}" DESTINATION bin)
endif()
if(BUILD_TESTING)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME cli_smoke COMMAND "${Python3_EXECUTABLE}" -IB
            "${PROJECT_SOURCE_DIR}/tests/cli_smoke.py" "$<TARGET_FILE:llms>")
        set_tests_properties(cli_smoke PROPERTIES TIMEOUT 45)
        if(STUDIO_BUILD_DAEMON)
            add_test(NAME daemon_smoke COMMAND "${Python3_EXECUTABLE}" -IB
                "${PROJECT_SOURCE_DIR}/tests/daemon_smoke.py" "$<TARGET_FILE:llms>")
            set_tests_properties(daemon_smoke PROPERTIES TIMEOUT 60)
        endif()
    endif()
endif()
