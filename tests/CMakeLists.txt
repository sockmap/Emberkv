add_library(emberkv_test_support STATIC support/scratch.c support/model.c)
target_link_libraries(emberkv_test_support PRIVATE emberkv_flags)
target_include_directories(emberkv_test_support PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/include)

add_library(emberkv_redirected OBJECT ${EMBERKV_ENGINE_SOURCES})
target_link_libraries(emberkv_redirected PRIVATE emberkv_flags)
target_include_directories(emberkv_redirected PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_options(emberkv_redirected PRIVATE /FI${CMAKE_CURRENT_SOURCE_DIR}/support/fault_redirect.h)

add_library(emberkv_with_faults STATIC
  $<TARGET_OBJECTS:emberkv_redirected> ${EMBERKV_PLATFORM_SOURCES} support/fault.c)
target_link_libraries(emberkv_with_faults PRIVATE emberkv_flags PUBLIC bcrypt)
target_include_directories(emberkv_with_faults PUBLIC ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/include)

function(emberkv_add_test name engine)
  add_executable(${name} ${name}.c)
  target_link_libraries(${name} PRIVATE emberkv_flags emberkv_test_support ${engine})
  if(NOT ARGN)
    add_test(NAME ${name} COMMAND ${name})
  endif()
  foreach(group IN LISTS ARGN)
    add_test(NAME ${name}_${group} COMMAND ${name} ${group})
  endforeach()
endfunction()

emberkv_add_test(test_checksums emberkv)
emberkv_add_test(test_index emberkv)
emberkv_add_test(test_format emberkv)
emberkv_add_test(test_platform emberkv)
emberkv_add_test(test_store emberkv)
emberkv_add_test(test_model emberkv)
emberkv_add_test(test_recovery emberkv truncation bitflips damage)
emberkv_add_test(test_faults emberkv_with_faults halt drop zero once)
emberkv_add_test(test_crash emberkv_with_faults)

if(EMBERKV_BUILD_CLI)
  add_test(NAME test_cli COMMAND ${CMAKE_COMMAND}
    -DEMBERKV=$<TARGET_FILE:emberkv_cli> -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_test.cmake)
endif()

if(EMBERKV_ASAN)
  get_filename_component(compiler_dir "${CMAKE_C_COMPILER}" DIRECTORY)
  get_property(all_tests DIRECTORY PROPERTY TESTS)
  set_tests_properties(${all_tests} PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${compiler_dir}")
endif()
