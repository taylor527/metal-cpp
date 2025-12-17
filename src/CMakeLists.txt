# Get all project dir
FILE(GLOB sample_projects ${CMAKE_CURRENT_SOURCE_DIR}/learn-metal/*)

# For each project dir, build a target
FOREACH(project ${sample_projects})
    IF(IS_DIRECTORY ${project})
        # Get project name and all sources
        get_filename_component(project-name ${project} NAME)
        FILE(GLOB ${project}-src ${project}/*.cpp)
        FILE(GLOB ${project}-metal ${project}/*.metal)

        # Create executable and link target
        add_executable(${project-name} ${${project}-src})
        target_link_libraries(${project-name} METAL_CPP)

        # Copy .metal files to build directory
        FOREACH(metal_file ${${project}-metal})
            get_filename_component(metal_filename ${metal_file} NAME)
            add_custom_command(
                TARGET ${project-name} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${metal_file}
                    $<TARGET_FILE_DIR:${project-name}>/${metal_filename}
                COMMENT "Copying ${metal_filename} to build directory"
            )
        ENDFOREACH()

        message(STATUS "Adding ${project-name}")
        
    ENDIF()
ENDFOREACH()