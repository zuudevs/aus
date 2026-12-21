cmake_minimum_required(VERSION 4.4.4)
project(
	aus
	VERSION 0.1.0
	HOMEPAGE_URL https://github.com/zuudevs/aus
	LANGUAGES CXX
)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(Git REQUIRED)

include("${CMAKE_SOURCE_DIR}/cmake/modules/HandleClangTidy.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/modules/HandleClangFormat.cmake")

if(TOTP_BUILD)
	add_subdirectory("${CMAKE_SOURCE_DIR}/libs/totp")
endif()

message("")
message(STATUS "Project Name     : ${CMAKE_PROJECT_NAME}")
message(STATUS "Build Type       : ${CMAKE_BUILD_TYPE}")
message(STATUS "Build Tool       : ${CMAKE_GENERATOR}")
message(STATUS "C++ Compiler     : ${CMAKE_CXX_COMPILER}")
message(STATUS "System Processor : ${CMAKE_SYSTEM_PROCESSOR}")
message(STATUS "Git commit hash  : ${GIT_COMMIT_HASH}")
message("")