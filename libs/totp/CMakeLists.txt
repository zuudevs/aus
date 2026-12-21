set(LIB_NAME "TOTP")
set(BINDINGS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bindings")
set(VERSION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/.version")
set(LIB_VERSION_NUMBER "")

if(NOT EXISTS ${VERSION_FILE})
	message(SEND_ERROR "Version file not exists.")
endif()

file(SIZE ${VERSION_FILE} VERSION_FILE_SIZE)

if(NOT ${VERSION_FILE_SIZE} EQUAL 8)
	message(SEND_ERROR "Version file content invalid.")
endif()

if(${CMAKE_BUILD_TYPE} STREQUAL "Debug")
	file(READ ${VERSION_FILE} LIB_VERSION_NUMBER)
elseif(${CMAKE_BUILD_TYPE} STREQUAL "Release")
	string(TIMESTAMP LIB_VERSION_NUMBER "%Y%m%d" UTC)
	file(WRITE ${VERSION_FILE} ${LIB_VERSION_NUMBER})
endif()


message(STATUS "LIB_VERSION : ${LIB_VERSION_NUMBER}")

if("${CMAKE_SYSTEM_PROCESSOR}" MATCHES "^wasm(32|64)$")
    set(BINDING_TARGETS "js")

    add_executable(${LIB_NAME}
        "${CMAKE_CURRENT_SOURCE_DIR}/src/${LIB_NAME}.cpp"
    )

    set_target_properties(${LIB_NAME} PROPERTIES
        SUFFIX ".wasm"
    )

    target_link_options(${LIB_NAME} PRIVATE
        -nostdlib
        -Wl,--no-entry
        -Wl,--export-dynamic
    )

    add_custom_command(
        TARGET ${LIB_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "${BINDINGS_DIR}/${BINDING_TARGETS}/src/wasm"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:${LIB_NAME}>"
            "${BINDINGS_DIR}/${BINDING_TARGETS}/src/wasm/$<TARGET_FILE_NAME:${LIB_NAME}>"
    )
else()
    add_library(${LIB_NAME} SHARED
        "${CMAKE_CURRENT_SOURCE_DIR}/src/${LIB_NAME}.cpp"
    )

    target_compile_definitions(${LIB_NAME} PRIVATE
        TOTP_BUILD_SHARED
    )

    if(NOT WIN32 AND NOT APPLE)
        target_link_options(${LIB_NAME} PRIVATE
            -nostdlib
        )
    endif()
endif()

target_compile_definitions(${LIB_NAME}
	PRIVATE
		${LIB_NAME}=${LIB_VERSION_NUMBER}
)

target_compile_options(${LIB_NAME} PRIVATE
    -ffreestanding
    -fno-exceptions
    -fno-rtti
    $<$<CONFIG:Release>:-O3>
    $<$<CONFIG:Release>:-DNDEBUG>
)
