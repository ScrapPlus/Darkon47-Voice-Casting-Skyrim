# VoiceCasting.dll: the native half of Voice Casting (spell description line; later the recogniser).
cmake_minimum_required(VERSION 3.21)
project(voicecasting LANGUAGES CXX VERSION 0.11.3)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)

# CommonLibSSE-NG source tree, 13.1.0 (commit 12d61f3c), the release Spell Leveling builds for 1.6.1170.
# build.ps1 passes the real location.
set(COMMONLIB_DIR "C:/ClaudeCoding/extern/CommonLibSSE-NG" CACHE PATH "CommonLibSSE-NG source tree")
add_subdirectory("${COMMONLIB_DIR}" commonlib)
if(NOT COMMAND add_commonlibsse_plugin)
	include("${COMMONLIB_DIR}/cmake/CommonLibSSE.cmake")
endif()

find_package(nlohmann_json CONFIG REQUIRED)

add_commonlibsse_plugin(voicecasting
	AUTHOR "Darkon47"
	NAME "VoiceCasting"
	VERSION ${PROJECT_VERSION}
	SOURCES src/main.cpp src/table.cpp src/describe.cpp src/papyrus.cpp src/listen.cpp src/recog.cpp src/incant.cpp src/incant_core.cpp src/api.cpp src/page.cpp src/train.cpp)

set_target_properties(voicecasting PROPERTIES OUTPUT_NAME "VoiceCasting")
target_include_directories(voicecasting PRIVATE src)
target_precompile_headers(voicecasting PRIVATE src/pch.h)
# recog.cpp is the Windows/SAPI side and must not see CommonLib's headers
set_source_files_properties(src/recog.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
target_link_libraries(voicecasting PRIVATE nlohmann_json::nlohmann_json sapi ole32 user32)

# test tool: the recogniser on its own, over WAV files (see test/run.ps1)
# test tool: the incantation generator on made-up spells (see test/incanttest.cpp)
add_executable(incanttest test/incanttest.cpp src/incant_core.cpp)
target_include_directories(incanttest PRIVATE src)

add_executable(recotest test/recotest.cpp src/recog.cpp src/incant_core.cpp)
target_include_directories(recotest PRIVATE src)
target_link_libraries(recotest PRIVATE sapi ole32 user32)

# the public API header compiled alone, with its layout pinned (test/apicheck.cpp)
add_executable(apicheck test/apicheck.cpp)


# The two add-ons, built on nothing but the public headers (include/VoiceCastingAPI.h and
# include/VoiceCastingAddon.h). Each lives in its own repository, checked out as a git submodule
# under ../submods/<Name>; a missing checkout is skipped.
foreach(submod Metamagic Recitations)
	string(TOLOWER ${submod} folder)
	set(submod_dir "${CMAKE_CURRENT_SOURCE_DIR}/../submods/${submod}")
	if(NOT EXISTS "${submod_dir}/src/main.cpp")
		message(STATUS "add-on ${submod}: not checked out (git submodule update --init), skipped")
		continue()
	endif()
	file(STRINGS "${submod_dir}/VERSION" submod_version LIMIT_COUNT 1)
	add_commonlibsse_plugin(vc_${folder}
		AUTHOR "Darkon47"
		NAME "VoiceCasting${submod}"
		VERSION ${submod_version}
		SOURCES "${submod_dir}/src/main.cpp")
	target_include_directories(vc_${folder} PRIVATE include)
	target_precompile_headers(vc_${folder} PRIVATE src/pch.h)
	target_link_libraries(vc_${folder} PRIVATE nlohmann_json::nlohmann_json)
	set_target_properties(vc_${folder} PROPERTIES OUTPUT_NAME "VoiceCasting${submod}")
endforeach()
