cmake_minimum_required(VERSION 3.50)
project(Big-Math LANGUAGES CXX VERSION 1.0)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/lib)

if(UNIX AND NOT APPLE)
    set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
endif()

if(MSVC)
    add_compile_options("/utf-8" "/Wall" "/permissive-" "/sdl" "/analyze")
else()
    add_compile_options("-finput-charset=UTF-8" "-fexec-charset=UTF-8" "-Wall" "-Wextra" "-Wpedantic")
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options("-fanalyzer")
endif()

if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    add_compile_options("-fanalyzer")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

enable_testing()

add_subdirectory(third_party/doctest)
add_subdirectory(tests)
add_subdirectory(src)