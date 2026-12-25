function(emberkv_add_test name)
  add_executable(${name} ${name}.c)
  target_link_libraries(${name} PRIVATE emberkv_flags emberkv)
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/src)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

emberkv_add_test(test_checksums)
emberkv_add_test(test_index)
