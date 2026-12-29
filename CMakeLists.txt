cmake_minimum_required(VERSION 3.14)
project(exprc LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(EXPRC_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

add_library(exprc_core STATIC
  src/ast.cpp
  src/bytecode.cpp
  src/checker.cpp
  src/diagnostics.cpp
  src/json.cpp
  src/lexer.cpp
  src/optimizer.cpp
  src/parser.cpp
  src/pipeline.cpp
  src/value.cpp
  src/vm.cpp
)
target_include_directories(exprc_core PUBLIC src)
target_compile_features(exprc_core PUBLIC cxx_std_17)
set_target_properties(exprc_core PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(exprc_core PUBLIC -Wall -Wextra -Wpedantic -Werror)
if(EXPRC_SANITIZE)
  set(sanitize -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  target_compile_options(exprc_core PUBLIC ${sanitize})
  target_link_options(exprc_core PUBLIC ${sanitize})
endif()

add_executable(exprc src/main.cpp)
target_link_libraries(exprc PRIVATE exprc_core)

enable_testing()
add_executable(unit_tests tests/unit_tests.cpp)
target_link_libraries(unit_tests PRIVATE exprc_core)
add_test(NAME unit COMMAND unit_tests)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME integration
           COMMAND ${CMAKE_COMMAND} -E env EXPRC=$<TARGET_FILE:exprc>
                   ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/integration_tests.py)
endif()
