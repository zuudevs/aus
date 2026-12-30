set(AUS_TOTP_TARGET "TOTP")
set(AUS_TOTP_VERSION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
set(AUS_TOTP_ABI_VERSION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/ABI_VERSION")

file(READ "${AUS_TOTP_VERSION_FILE}" AUS_TOTP_VERSION)
string(STRIP "${AUS_TOTP_VERSION}" AUS_TOTP_VERSION)
if(NOT AUS_TOTP_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
	message(FATAL_ERROR
		"${AUS_TOTP_VERSION_FILE} must contain a SemVer MAJOR.MINOR.PATCH value, "
		"got '${AUS_TOTP_VERSION}'."
	)
endif()
set(TOTP_VERSION_MAJOR "${CMAKE_MATCH_1}")
set(TOTP_VERSION_MINOR "${CMAKE_MATCH_2}")
set(TOTP_VERSION_PATCH "${CMAKE_MATCH_3}")
set(TOTP_VERSION "${AUS_TOTP_VERSION}")

file(READ "${AUS_TOTP_ABI_VERSION_FILE}" AUS_TOTP_ABI_VERSION)
string(STRIP "${AUS_TOTP_ABI_VERSION}" AUS_TOTP_ABI_VERSION)
if(NOT AUS_TOTP_ABI_VERSION MATCHES "^[1-9][0-9]*$")
	message(FATAL_ERROR
		"${AUS_TOTP_ABI_VERSION_FILE} must contain a positive integer, "
		"got '${AUS_TOTP_ABI_VERSION}'."
	)
endif()
set(TOTP_ABI_VERSION "${AUS_TOTP_ABI_VERSION}")

# The JavaScript package is released in lockstep with the TOTP core. Fail at
# configure time if the two versions drift apart.
file(READ
	"${CMAKE_CURRENT_SOURCE_DIR}/bindings/js/package.json"
	AUS_TOTP_JS_PACKAGE_JSON
)
string(JSON AUS_TOTP_JS_VERSION GET "${AUS_TOTP_JS_PACKAGE_JSON}" "version")
if(NOT AUS_TOTP_JS_VERSION STREQUAL TOTP_VERSION)
	message(FATAL_ERROR
		"Version mismatch: libs/totp/VERSION is ${TOTP_VERSION} but "
		"libs/totp/bindings/js/package.json is ${AUS_TOTP_JS_VERSION}. "
		"Keep the TOTP core and @zuudevs/totp package in lockstep."
	)
endif()

set(AUS_TOTP_GENERATED_INCLUDE_DIR
	"${CMAKE_CURRENT_BINARY_DIR}/include"
)
configure_file(
	"${CMAKE_CURRENT_SOURCE_DIR}/include/totp/version.hpp.in"
	"${AUS_TOTP_GENERATED_INCLUDE_DIR}/totp/version.hpp"
	@ONLY
	NEWLINE_STYLE LF
)
configure_file(
	"${CMAKE_CURRENT_SOURCE_DIR}/bindings/js/src/version.js.in"
	"${CMAKE_CURRENT_SOURCE_DIR}/bindings/js/src/version.js"
	@ONLY
	NEWLINE_STYLE LF
)

message(STATUS "TOTP version: ${TOTP_VERSION} (ABI ${TOTP_ABI_VERSION})")

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^wasm(32|64)$")
	set(AUS_TOTP_JS_WASM_DIR
		"${CMAKE_CURRENT_SOURCE_DIR}/bindings/js/src/wasm"
	)

	add_executable(${AUS_TOTP_TARGET}
		"${CMAKE_CURRENT_SOURCE_DIR}/src/totp.cpp"
	)

	set_target_properties(${AUS_TOTP_TARGET} PROPERTIES
		OUTPUT_NAME "totp"
		SUFFIX ".wasm"
	)

	target_include_directories(${AUS_TOTP_TARGET}
		PUBLIC
			"${CMAKE_CURRENT_SOURCE_DIR}/include"
			"${AUS_TOTP_GENERATED_INCLUDE_DIR}"
	)

	target_link_options(${AUS_TOTP_TARGET} PRIVATE
		-nostdlib
		-Wl,--no-entry
		-Wl,--export-dynamic
	)

	add_custom_command(
		TARGET ${AUS_TOTP_TARGET} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory "${AUS_TOTP_JS_WASM_DIR}"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different
			"$<TARGET_FILE:${AUS_TOTP_TARGET}>"
			"${AUS_TOTP_JS_WASM_DIR}/totp.wasm"
		COMMENT "Copying totp.wasm to the JavaScript package"
		VERBATIM
	)
else()
	include(GNUInstallDirs)

	add_library(${AUS_TOTP_TARGET} SHARED
		"${CMAKE_CURRENT_SOURCE_DIR}/src/totp.cpp"
	)

	target_compile_definitions(${AUS_TOTP_TARGET} PRIVATE
		TOTP_BUILD_SHARED
	)

	target_include_directories(${AUS_TOTP_TARGET}
		PUBLIC
			"$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
			"$<BUILD_INTERFACE:${AUS_TOTP_GENERATED_INCLUDE_DIR}>"
			"$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
	)

	set_target_properties(${AUS_TOTP_TARGET} PROPERTIES
		OUTPUT_NAME "totp"
		VERSION "${TOTP_VERSION}"
		SOVERSION "${TOTP_ABI_VERSION}"
		POSITION_INDEPENDENT_CODE ON
	)

	if(WIN32)
		set_target_properties(${AUS_TOTP_TARGET} PROPERTIES
			WINDOWS_EXPORT_ALL_SYMBOLS ON
		)
	elseif(NOT APPLE)
		target_link_options(${AUS_TOTP_TARGET} PRIVATE
			-nostdlib
		)
	endif()

	install(TARGETS ${AUS_TOTP_TARGET}
		EXPORT ausTotpTargets
		RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
		LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
		ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
	)
	install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/"
		DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
		FILES_MATCHING PATTERN "*.hpp"
	)
	install(FILES "${AUS_TOTP_GENERATED_INCLUDE_DIR}/totp/version.hpp"
		DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/totp"
	)

	if(AUS_BUILD_TESTS)
		add_executable(totp_tests
			"${CMAKE_CURRENT_SOURCE_DIR}/tests/totp_test.cpp"
		)
		target_link_libraries(totp_tests PRIVATE ${AUS_TOTP_TARGET})
		add_test(NAME totp.native COMMAND totp_tests)

		if(WIN32)
			add_custom_command(
				TARGET totp_tests POST_BUILD
				COMMAND ${CMAKE_COMMAND} -E copy_if_different
					"$<TARGET_FILE:${AUS_TOTP_TARGET}>"
					"$<TARGET_FILE_DIR:totp_tests>"
				VERBATIM
			)
		endif()
	endif()
endif()

target_compile_features(${AUS_TOTP_TARGET} PRIVATE cxx_std_23)

target_compile_options(${AUS_TOTP_TARGET} PRIVATE
	-ffreestanding
	-fno-exceptions
	-fno-rtti
	$<$<CONFIG:Release>:-O3>
	$<$<CONFIG:Release>:-DNDEBUG>
)
