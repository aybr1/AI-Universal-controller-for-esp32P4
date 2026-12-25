cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ai_universal_controller)

# IDF 6.1 response files can retain a malformed Picolibc path after libc changes.
idf_toolchain_remove_flags(COMPILE_OPTIONS "specs=" "/build/specs/")
