cmake_minimum_required(VERSION 3.20)
project(raw_http_cpp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(http_core STATIC
    src/config.cpp
    src/http.cpp
    src/parser.cpp
    src/router.cpp
    src/server.cpp
)
target_include_directories(http_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(http_core PRIVATE -Wall -Wextra -Wpedantic -Werror -O2)
target_link_libraries(http_core PUBLIC pthread)

add_executable(http_server src/main.cpp)
target_link_libraries(http_server PRIVATE http_core)
target_compile_options(http_server PRIVATE -Wall -Wextra -Wpedantic -Werror -O2)

add_executable(http_tests tests/test_http.cpp)
target_link_libraries(http_tests PRIVATE http_core)
target_compile_options(http_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -O2)

enable_testing()
add_test(NAME unit_tests COMMAND http_tests)
