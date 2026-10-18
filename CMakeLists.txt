cmake_minimum_required(VERSION 3.20)
project(FileCollector LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Сборка с ThreadSanitizer для поиска гонок данных: cmake -DFILE_COLLECTOR_TSAN=ON ...
option(FILE_COLLECTOR_TSAN "Build with ThreadSanitizer" OFF)
if(FILE_COLLECTOR_TSAN)
    add_compile_options(-fsanitize=thread -g -O1)
    add_link_options(-fsanitize=thread)
endif()

find_package(Threads REQUIRED)

add_library(file_collector
    src/FileCollector.cpp
)
target_include_directories(file_collector PUBLIC include)
target_link_libraries(file_collector PUBLIC Threads::Threads)

# ---- Тесты (GTest) ----
enable_testing()

find_package(GTest QUIET)
if(NOT GTest_FOUND)
    include(FetchContent)
    FetchContent_Declare(
        googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
endif()

add_executable(file_collector_tests
    tests/FileCollectorTests.cpp
    tests/ConcurrencyTests.cpp
)
target_link_libraries(file_collector_tests PRIVATE file_collector GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(file_collector_tests)
