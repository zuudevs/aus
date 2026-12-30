cmake_minimum_required(VERSION 4.4.4)

project(
	aus
	HOMEPAGE_URL https://github.com/zuudevs/aus
	LANGUAGES CXX
)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake/modules")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(AusOptions)

if(AUS_BUILD_TESTS)
	enable_testing()
endif()

include(HandleClangTidy)
include(HandleClangFormat)

if(AUS_BUILD_TOTP)
	add_subdirectory("${CMAKE_SOURCE_DIR}/libs/totp")
endif()

if(AUS_DESKTOP_BUILD)
	if(NOT AUS_BUILD_TOTP)
		message(FATAL_ERROR "AUS_DESKTOP_BUILD requires AUS_BUILD_TOTP=ON.")
	endif()
	add_subdirectory("${CMAKE_SOURCE_DIR}/app/desktop")
endif()

message("")
message(STATUS "Project      : ${CMAKE_PROJECT_NAME}")
message(STATUS "Build type   : ${CMAKE_BUILD_TYPE}")
message(STATUS "Generator    : ${CMAKE_GENERATOR}")
message(STATUS "C++ compiler : ${CMAKE_CXX_COMPILER}")
message(STATUS "Processor    : ${CMAKE_SYSTEM_PROCESSOR}")
message(STATUS "Tests        : ${AUS_BUILD_TESTS}")
message("")
