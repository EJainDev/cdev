cmake_minimum_required(VERSION 3.20)
project(example LANGUAGES C)
execute_process(COMMAND "${CMAKE_COMMAND}" -E echo "add_executable(dynamic main.c)"
                OUTPUT_VARIABLE program)
cmake_language(EVAL CODE "${program}")
