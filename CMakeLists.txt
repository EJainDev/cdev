cmake_minimum_required(VERSION 4.4)
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "f35a9ac6-8463-4d38-8eec-5d6008153e7d")
project(cdev VERSION 1.0.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(json-c CONFIG REQUIRED)
add_executable(cdev src/cdev.cpp src/evaluated.cpp src/init.cpp src/edits.cpp src/version.cpp)
target_link_libraries(cdev PRIVATE json-c::json-c)
set(CDEV_VERSION "${PROJECT_VERSION}-rc.4")
target_compile_definitions(cdev PRIVATE CDEV_VERSION="${CDEV_VERSION}")
target_sources(cdev PRIVATE src/native/model.cpp src/native/graph.cpp src/native/cli.cpp
  src/native/providers.cpp src/native/distribution.cpp src/native/runner.cpp src/native/quality.cpp
  src/native/executor.cpp src/native/toolchain.cpp src/native/managed.cpp
  src/native/dependency.cpp src/native/lock.cpp src/native/packages.cpp src/native/registry.cpp)
# Never replace a different tool with the same command name.
install(CODE [[
  set(dest "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/bin/cdev")
  if(IS_SYMLINK "${dest}" OR EXISTS "${dest}")
    message(FATAL_ERROR "Refusing to overwrite ${dest}. Choose a fresh private prefix.")
  endif()
]])
install(TARGETS cdev RUNTIME DESTINATION bin)
install(FILES LICENSE THIRD-PARTY.md README.md RELEASE.md RELEASE-PINS.md DESTINATION share/doc/cdev)
install(DIRECTORY docs/ DESTINATION share/doc/cdev/docs
  FILES_MATCHING PATTERN "*.rst" PATTERN "*.svg" PATTERN "*.css"
  PATTERN "_build" EXCLUDE PATTERN "__pycache__" EXCLUDE)
include(CTest)
if(BUILD_TESTING)
  set(CMAKE_CXX_MODULE_STD ON)
  find_package(AnnoTest 1.0.0 EXACT CONFIG REQUIRED)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_executable(cli_tests tests/suite.cpp)
  target_link_libraries(cli_tests PRIVATE annotest::annotest)
  add_test(NAME cli COMMAND cli_tests)
  set_tests_properties(cli PROPERTIES ENVIRONMENT
    "CLI=$<TARGET_FILE:cdev>;SCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.py;PYTHON=${Python3_EXECUTABLE};AnnoTest_DIR=${AnnoTest_DIR};CMAKE_BUILD_PARALLEL_LEVEL=1")
endif()
set(CPACK_PACKAGE_VENDOR "EJainDev")
set(CPACK_PACKAGE_VERSION "${CDEV_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "EJainDev-cdev-${CDEV_VERSION}-${CMAKE_SYSTEM_NAME}")
set(CPACK_GENERATOR TGZ)
include(CPack)
