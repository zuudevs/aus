set(AUS_DESKTOP_APP_NAME "Aus")
set(AUS_DESKTOP_APP_ID "com.zuudevs.aus")

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" AUS_DESKTOP_VERSION)
string(STRIP "${AUS_DESKTOP_VERSION}" AUS_DESKTOP_VERSION)
if(NOT AUS_DESKTOP_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
	message(FATAL_ERROR
		"app/desktop/VERSION must contain a SemVer MAJOR.MINOR.PATCH value, "
		"got '${AUS_DESKTOP_VERSION}'."
	)
endif()
set(AUS_DESKTOP_VERSION_MAJOR "${CMAKE_MATCH_1}")
set(AUS_DESKTOP_VERSION_MINOR "${CMAKE_MATCH_2}")
set(AUS_DESKTOP_VERSION_PATCH "${CMAKE_MATCH_3}")

configure_file(
	"${CMAKE_CURRENT_SOURCE_DIR}/include/aus/desktop/version.hpp.in"
	"${CMAKE_CURRENT_BINARY_DIR}/include/aus/desktop/version.hpp"
	@ONLY
	NEWLINE_STYLE LF
)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(SDL3 CONFIG REQUIRED)
find_package(SDL3_ttf CONFIG REQUIRED)
find_package(SDL3_image CONFIG REQUIRED)
find_package(unofficial-sodium CONFIG REQUIRED)
find_package(yyjson CONFIG REQUIRED)

set(AUS_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets")
set(AUS_TOKENS_DIR "${CMAKE_SOURCE_DIR}/design/tokens")
set(AUS_TOOLS_DIR "${CMAKE_SOURCE_DIR}/tools")
set(AUS_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(AUS_GENERATED_INCLUDE_DIR "${AUS_GENERATED_DIR}/include")

set(AUS_DESIGN_GENERATOR "${AUS_TOOLS_DIR}/design_tokens/generate.py")
set(AUS_FONTS_GENERATOR "${AUS_TOOLS_DIR}/desktop_assets/generate_fonts.py")
set(AUS_ATLAS_GENERATOR "${AUS_TOOLS_DIR}/desktop_assets/generate_atlas.py")

set(AUS_TOKEN_FILES
	"${AUS_TOKENS_DIR}/colors.yaml"
	"${AUS_TOKENS_DIR}/motion.yaml"
	"${AUS_TOKENS_DIR}/rounded.yaml"
	"${AUS_TOKENS_DIR}/spacing.yaml"
	"${AUS_TOKENS_DIR}/typography.yaml"
)

set(AUS_TOKEN_HEADERS
	"${AUS_GENERATED_INCLUDE_DIR}/vars/palette.hpp"
	"${AUS_GENERATED_INCLUDE_DIR}/vars/spacing.hpp"
	"${AUS_GENERATED_INCLUDE_DIR}/vars/rounded.hpp"
	"${AUS_GENERATED_INCLUDE_DIR}/vars/typography.hpp"
	"${AUS_GENERATED_INCLUDE_DIR}/vars/motion.hpp"
)

add_custom_command(
	OUTPUT ${AUS_TOKEN_HEADERS}
	BYPRODUCTS
		"${AUS_GENERATED_DIR}/web/tokens.css"
		"${AUS_GENERATED_DIR}/web/tokens.ts"
	COMMAND ${Python3_EXECUTABLE} "${AUS_DESIGN_GENERATOR}"
		--tokens "${AUS_TOKENS_DIR}"
		--cpp-out "${AUS_GENERATED_INCLUDE_DIR}/vars"
		--web-out "${AUS_GENERATED_DIR}/web"
	DEPENDS
		"${AUS_DESIGN_GENERATOR}"
		${AUS_TOKEN_FILES}
	COMMENT "Generating design tokens"
	VERBATIM
)

file(GLOB AUS_FONT_FILES CONFIGURE_DEPENDS "${AUS_ASSETS_DIR}/fonts/*.ttf")
if(NOT AUS_FONT_FILES)
	message(FATAL_ERROR "No font files found in ${AUS_ASSETS_DIR}/fonts")
endif()

set(AUS_FONT_HEADER "${AUS_GENERATED_INCLUDE_DIR}/vars/font_assets.hpp")
add_custom_command(
	OUTPUT "${AUS_FONT_HEADER}"
	COMMAND ${Python3_EXECUTABLE} "${AUS_FONTS_GENERATOR}"
		--fonts-dir "${AUS_ASSETS_DIR}/fonts"
		--out-header "${AUS_FONT_HEADER}"
		--copy-dir "${CMAKE_CURRENT_BINARY_DIR}/assets/fonts"
	DEPENDS
		"${AUS_FONTS_GENERATOR}"
		${AUS_FONT_FILES}
	COMMENT "Generating font asset table"
	VERBATIM
)

file(GLOB AUS_ICON_FILES CONFIGURE_DEPENDS "${AUS_ASSETS_DIR}/icons/*.svg")
if(NOT AUS_ICON_FILES)
	message(FATAL_ERROR "No icon files found in ${AUS_ASSETS_DIR}/icons")
endif()

set(AUS_ATLAS_HEADER "${AUS_GENERATED_INCLUDE_DIR}/vars/atlas.hpp")
set(AUS_ATLAS_SVG "${CMAKE_CURRENT_BINARY_DIR}/assets/images/atlas.svg")
add_custom_command(
	OUTPUT "${AUS_ATLAS_HEADER}" "${AUS_ATLAS_SVG}"
	COMMAND ${Python3_EXECUTABLE} "${AUS_ATLAS_GENERATOR}"
		--icons-dir "${AUS_ASSETS_DIR}/icons"
		--rounded-yaml "${AUS_TOKENS_DIR}/rounded.yaml"
		--out-header "${AUS_ATLAS_HEADER}"
		--out-svg "${AUS_ATLAS_SVG}"
	DEPENDS
		"${AUS_ATLAS_GENERATOR}"
		"${AUS_TOKENS_DIR}/rounded.yaml"
		${AUS_ICON_FILES}
	COMMENT "Generating icon and primitive atlas"
	VERBATIM
)

add_custom_target(aus_desktop_codegen
	DEPENDS
		${AUS_TOKEN_HEADERS}
		"${AUS_FONT_HEADER}"
		"${AUS_ATLAS_HEADER}"
		"${AUS_ATLAS_SVG}"
)

add_library(aus_desktop_core STATIC
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/account_service.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/backup_service.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/base32.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/file_vault_store.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/generate_totp.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/totp_runtime.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/vault_codec.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/vault_crypto.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/vault_error.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/vault_service.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/application/vault_validation.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/domain/secure_bytes.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/domain/vault_data.cpp"
)

target_include_directories(aus_desktop_core
	PUBLIC
		"$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
		"$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
)

target_compile_features(aus_desktop_core PUBLIC cxx_std_23)
target_link_libraries(aus_desktop_core
	PRIVATE
		TOTP
		unofficial-sodium::sodium
		yyjson::yyjson
)

add_library(aus_desktop_ui STATIC
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/app_model.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/application.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/draw_list.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/event_loop_measurement.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/input.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/loop_scheduler.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/resources.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/sdl_renderer.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/theme.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/widgets.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/window_chrome.cpp"
)

add_dependencies(aus_desktop_ui aus_desktop_codegen)

# The generated vars/* headers (palette, typography, atlas, ...) are part of the
# public UI vocabulary: draw commands reference MaterialId / TextStyleId handles,
# so consumers of this target must be able to resolve them. They are renderer
# independent, so exposing them publicly does not leak SDL.
target_include_directories(aus_desktop_ui
	PUBLIC
		"$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
		"${AUS_GENERATED_INCLUDE_DIR}"
)

target_compile_definitions(aus_desktop_ui
	PRIVATE
		AUS_DESKTOP_APP_NAME="${AUS_DESKTOP_APP_NAME}"
		AUS_DESKTOP_APP_ID="${AUS_DESKTOP_APP_ID}"
)

target_link_libraries(aus_desktop_ui
	PUBLIC
		aus_desktop_core
	PRIVATE
		SDL3::SDL3
		SDL3_ttf::SDL3_ttf
		SDL3_image::SDL3_image
)

function(aus_desktop_enable_warnings target)
	if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
		target_compile_options(${target} PRIVATE
			-Wall
			-Wextra
			-Wpedantic
		)
	elseif(MSVC)
		target_compile_options(${target} PRIVATE /W4)
	endif()
endfunction()

function(aus_desktop_copy_runtime_dlls target)
	if(WIN32)
		add_custom_command(
			TARGET ${target} POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E copy_if_different
				$<TARGET_RUNTIME_DLLS:${target}>
				"$<TARGET_FILE_DIR:${target}>"
			COMMAND_EXPAND_LISTS
			VERBATIM
		)
	endif()
endfunction()

aus_desktop_enable_warnings(aus_desktop_core)
aus_desktop_enable_warnings(aus_desktop_ui)

add_executable(${AUS_DESKTOP_APP_NAME}
	"${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp"
)

target_link_libraries(${AUS_DESKTOP_APP_NAME} PRIVATE aus_desktop_ui)
set_target_properties(${AUS_DESKTOP_APP_NAME} PROPERTIES
	OUTPUT_NAME "${AUS_DESKTOP_APP_NAME}"
	VERSION "${AUS_DESKTOP_VERSION}"
)
aus_desktop_enable_warnings(${AUS_DESKTOP_APP_NAME})
aus_desktop_copy_runtime_dlls(${AUS_DESKTOP_APP_NAME})

if(AUS_BUILD_TESTS)
	add_executable(aus_desktop_core_tests
		"${CMAKE_CURRENT_SOURCE_DIR}/tests/core_tests.cpp"
	)
	target_link_libraries(aus_desktop_core_tests PRIVATE aus_desktop_core)
	aus_desktop_enable_warnings(aus_desktop_core_tests)
	aus_desktop_copy_runtime_dlls(aus_desktop_core_tests)
	add_test(NAME desktop.core COMMAND aus_desktop_core_tests)

	add_executable(aus_desktop_vault_tests
		"${CMAKE_CURRENT_SOURCE_DIR}/tests/vault_tests.cpp"
	)
	target_link_libraries(aus_desktop_vault_tests PRIVATE aus_desktop_core)
	aus_desktop_enable_warnings(aus_desktop_vault_tests)
	aus_desktop_copy_runtime_dlls(aus_desktop_vault_tests)
	add_test(NAME desktop.vault COMMAND aus_desktop_vault_tests)

	add_executable(aus_desktop_account_tests
		"${CMAKE_CURRENT_SOURCE_DIR}/tests/account_tests.cpp"
	)
	target_link_libraries(aus_desktop_account_tests PRIVATE aus_desktop_core)
	aus_desktop_enable_warnings(aus_desktop_account_tests)
	aus_desktop_copy_runtime_dlls(aus_desktop_account_tests)
	add_test(NAME desktop.accounts COMMAND aus_desktop_account_tests)

	add_executable(aus_desktop_backup_tests
		"${CMAKE_CURRENT_SOURCE_DIR}/tests/backup_tests.cpp"
	)
	target_link_libraries(aus_desktop_backup_tests PRIVATE aus_desktop_core)
	aus_desktop_enable_warnings(aus_desktop_backup_tests)
	aus_desktop_copy_runtime_dlls(aus_desktop_backup_tests)
	add_test(NAME desktop.backup COMMAND aus_desktop_backup_tests)

	# The UI foundation is renderer independent: this test links aus_desktop_ui
	# but includes only the SDL-free headers, and SDL3 include directories are
	# private to aus_desktop_ui, so any SDL leakage into the widget layer would
	# break this target's compilation.
	add_executable(aus_desktop_ui_core_tests
		"${CMAKE_CURRENT_SOURCE_DIR}/tests/ui_core_tests.cpp"
	)
	target_link_libraries(aus_desktop_ui_core_tests PRIVATE aus_desktop_ui)
	aus_desktop_enable_warnings(aus_desktop_ui_core_tests)
	aus_desktop_copy_runtime_dlls(aus_desktop_ui_core_tests)
	add_test(NAME desktop.ui COMMAND aus_desktop_ui_core_tests)

	# Headless tests for the 7a UI layer (theme, TextField, AppModel vault
	# flow). Like desktop.ui, this links aus_desktop_ui but stays SDL-free.
	add_executable(aus_desktop_ui_app_tests
		"${CMAKE_CURRENT_SOURCE_DIR}/tests/ui_app_tests.cpp"
	)
	target_link_libraries(aus_desktop_ui_app_tests PRIVATE aus_desktop_ui)
	aus_desktop_enable_warnings(aus_desktop_ui_app_tests)
	aus_desktop_copy_runtime_dlls(aus_desktop_ui_app_tests)
	add_test(NAME desktop.ui.app COMMAND aus_desktop_ui_app_tests)

	# Color -> SDL conversion specializations and borderless window hit-test
	# classification live at the SDL boundary; this is the one UI test target
	# that links SDL3 directly.
	add_executable(aus_desktop_sdl_color_tests
		"${CMAKE_CURRENT_SOURCE_DIR}/tests/sdl_color_tests.cpp"
	)
	target_include_directories(aus_desktop_sdl_color_tests PRIVATE
		"${CMAKE_CURRENT_SOURCE_DIR}/src/ui"
	)
	target_link_libraries(aus_desktop_sdl_color_tests PRIVATE
		aus_desktop_ui
		SDL3::SDL3
	)
	aus_desktop_enable_warnings(aus_desktop_sdl_color_tests)
	aus_desktop_copy_runtime_dlls(aus_desktop_sdl_color_tests)
	add_test(NAME desktop.ui.sdl_color COMMAND aus_desktop_sdl_color_tests)
endif()

message(STATUS "Desktop version: ${AUS_DESKTOP_VERSION}")
