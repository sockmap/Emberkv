add_library(emberkv_test_support STATIC support/scratch.c)
target_link_libraries(emberkv_test_support PRIVATE emberkv_flags PUBLIC emberkv)
target_include_directories(emberkv_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)

function(emberkv_add_test name)
  add_executable(${name} ${name}.c)
  target_link_libraries(${name} PRIVATE emberkv_flags emberkv_test_support emberkv)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

emberkv_add_test(test_checksums)
emberkv_add_test(test_index)
emberkv_add_test(test_format)
emberkv_add_test(test_platform)
