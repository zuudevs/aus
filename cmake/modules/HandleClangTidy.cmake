find_program(RUN_CLANG_TIDY_SCRIPT NAMES "run-clang-tidy" "run-clang-tidy.py")

if(RUN_CLANG_TIDY_SCRIPT)
	find_package(Python3 COMPONENTS Interpreter QUIET)
endif()

if(RUN_CLANG_TIDY_SCRIPT AND Python3_Interpreter_FOUND)
	set(AUS_TIDY_FILTER
		".*[/\\\\](libs[/\\\\]totp|app[/\\\\]desktop)[/\\\\](include|src|tests)[/\\\\].*"
	)

	add_custom_target(tidy
		COMMAND ${Python3_EXECUTABLE} ${RUN_CLANG_TIDY_SCRIPT}
			-quiet
			-p ${CMAKE_BINARY_DIR}
			-config-file ${CMAKE_SOURCE_DIR}/.clang-tidy
			-warnings-as-errors=*
			"${AUS_TIDY_FILTER}"
		WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
		COMMENT "Running clang-tidy in parallel"
		VERBATIM
	)

	add_custom_target(tidy-fix
		COMMAND ${Python3_EXECUTABLE} ${RUN_CLANG_TIDY_SCRIPT}
			-quiet
			-p ${CMAKE_BINARY_DIR}
			-config-file ${CMAKE_SOURCE_DIR}/.clang-tidy
			-fix
			"${AUS_TIDY_FILTER}"
		WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
		COMMENT "Running clang-tidy with auto-fix"
		VERBATIM
	)
endif()
