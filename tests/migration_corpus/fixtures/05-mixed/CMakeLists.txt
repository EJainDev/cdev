cmake_minimum_required(VERSION 3.20)
project(example LANGUAGES C CXX)
set(header "${CMAKE_CURRENT_BINARY_DIR}/factor.h")
add_custom_command(OUTPUT "${header}"
  COMMAND "${CMAKE_COMMAND}" "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/factor.txt"
          "-DOUT=${header}" -P "${CMAKE_CURRENT_SOURCE_DIR}/make.cmake"
  DEPENDS factor.txt make.cmake VERBATIM)
add_library(objects OBJECT product.c "${header}")
target_include_directories(objects PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
add_executable(mixed main.cpp)
target_compile_features(mixed PRIVATE cxx_std_17)
target_link_libraries(mixed PRIVATE objects)
