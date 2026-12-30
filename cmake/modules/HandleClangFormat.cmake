find_program(CLANG_FORMAT_EXE NAMES clang-format)

if(CLANG_FORMAT_EXE)
	set(AUS_FORMAT_ROOTS
		"${CMAKE_SOURCE_DIR}/libs"
		"${CMAKE_SOURCE_DIR}/app/desktop/include"
		"${CMAKE_SOURCE_DIR}/app/desktop/src"
		"${CMAKE_SOURCE_DIR}/app/desktop/tests"
	)

	set(AUS_FORMAT_GLOBS "")
	foreach(root IN LISTS AUS_FORMAT_ROOTS)
		list(APPEND AUS_FORMAT_GLOBS
			"${root}/*.cpp"
			"${root}/*.hpp"
		)
	endforeach()

	file(GLOB_RECURSE AUS_FORMAT_FILES CONFIGURE_DEPENDS ${AUS_FORMAT_GLOBS})

	if(AUS_FORMAT_FILES)
		add_custom_target(format_check
			COMMAND ${CLANG_FORMAT_EXE}
				"--style=file:${CMAKE_SOURCE_DIR}/.clang-format"
				--dry-run
				--Werror
				${AUS_FORMAT_FILES}
			COMMENT "Checking C++ formatting with clang-format"
			VERBATIM
		)

		add_custom_target(format
			COMMAND ${CLANG_FORMAT_EXE}
				"--style=file:${CMAKE_SOURCE_DIR}/.clang-format"
				-i
				${AUS_FORMAT_FILES}
			COMMENT "Formatting C++ sources with clang-format"
			VERBATIM
		)
	endif()
endif()
