cmake_minimum_required(VERSION 3.21)
project(emberkv VERSION 1.0.0 DESCRIPTION "Embeddable crash-safe key-value store" LANGUAGES C)

if(NOT WIN32 OR NOT MSVC)
  message(FATAL_ERROR "Emberkv currently ships only a Windows platform layer and is tested only with MSVC.")
endif()

option(EMBERKV_BUILD_TESTS "Build the test suite" ${PROJECT_IS_TOP_LEVEL})
option(EMBERKV_ASAN "Build everything with AddressSanitizer" OFF)
option(EMBERKV_ANALYZE "Run the MSVC static analyser during the build" OFF)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(emberkv_flags INTERFACE)
target_compile_options(emberkv_flags INTERFACE /W4 /WX /utf-8)
target_compile_definitions(emberkv_flags INTERFACE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(EMBERKV_ASAN)
  target_compile_options(emberkv_flags INTERFACE /fsanitize=address /Zi)
  target_link_options(emberkv_flags INTERFACE /INCREMENTAL:NO /DEBUG)
endif()
if(EMBERKV_ANALYZE)
  target_compile_options(emberkv_flags INTERFACE /analyze)
endif()

set(EMBERKV_ENGINE_SOURCES
  ${CMAKE_CURRENT_SOURCE_DIR}/src/crc32c.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/siphash.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/index.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/buffer.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/format.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/batch.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/paths.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/status.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/manifest.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/segment.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/recovery.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/store.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/iterator.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/compact.c
  ${CMAKE_CURRENT_SOURCE_DIR}/src/verify.c)
set(EMBERKV_PLATFORM_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/platform_win32.c)

add_library(emberkv ${EMBERKV_ENGINE_SOURCES} ${EMBERKV_PLATFORM_SOURCES})
target_include_directories(emberkv PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_definitions(emberkv PRIVATE EMBERKV_BUILDING)
if(BUILD_SHARED_LIBS)
  target_compile_definitions(emberkv PUBLIC EMBERKV_SHARED)
endif()
target_link_libraries(emberkv PRIVATE $<BUILD_INTERFACE:emberkv_flags> bcrypt)

add_library(emberkv::emberkv ALIAS emberkv)

option(EMBERKV_BUILD_CLI "Build the emberkv command line tool" ${PROJECT_IS_TOP_LEVEL})
if(EMBERKV_BUILD_CLI)
  add_executable(emberkv_cli
    cli/main.c cli/arguments.c cli/report.c cli/commands.c cli/bench.c cli/terminal_win32.c)
  set_target_properties(emberkv_cli PROPERTIES OUTPUT_NAME emberkv RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/bin)
  target_link_libraries(emberkv_cli PRIVATE emberkv_flags emberkv)
endif()

include(cmake/Install.cmake)

if(EMBERKV_BUILD_TESTS)
  if(BUILD_SHARED_LIBS)
    message(FATAL_ERROR "The tests reach internal functions; configure with -DEMBERKV_BUILD_TESTS=OFF for a DLL.")
  endif()
  enable_testing()
  add_subdirectory(tests)
endif()
