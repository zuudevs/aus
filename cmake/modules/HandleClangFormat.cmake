find_program(CLANG_FORMAT_EXE NAMES clang-format)

if(CLANG_FORMAT_EXE)
    file(GLOB_RECURSE FORMAT_FILES CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/libs/*.hpp"
        "${CMAKE_SOURCE_DIR}/libs/*.cpp"
    )

    if(FORMAT_FILES)
        add_custom_target(format_check
            COMMAND ${CLANG_FORMAT_EXE} --dry-run --Werror ${FORMAT_FILES}
            COMMENT "Checking code formatting with clang-format"
        )

        add_custom_target(format
            COMMAND ${CLANG_FORMAT_EXE} -i ${FORMAT_FILES}
            COMMENT "Formatting code with clang-format"
        )
    endif()
endif()