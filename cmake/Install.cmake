include(CMakePackageConfigHelpers)
include(GNUInstallDirs)

set(package_dir ${CMAKE_INSTALL_LIBDIR}/cmake/emberkv)

install(TARGETS emberkv EXPORT emberkvTargets)
install(DIRECTORY include/emberkv DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT emberkvTargets NAMESPACE emberkv:: DESTINATION ${package_dir})
if(EMBERKV_BUILD_CLI)
  install(TARGETS emberkv_cli)
endif()

configure_package_config_file(cmake/emberkvConfig.cmake.in ${PROJECT_BINARY_DIR}/emberkvConfig.cmake
  INSTALL_DESTINATION ${package_dir})
write_basic_package_version_file(${PROJECT_BINARY_DIR}/emberkvConfigVersion.cmake
  COMPATIBILITY SameMajorVersion)
install(FILES ${PROJECT_BINARY_DIR}/emberkvConfig.cmake ${PROJECT_BINARY_DIR}/emberkvConfigVersion.cmake
  DESTINATION ${package_dir})
