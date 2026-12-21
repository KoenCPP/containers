cmake_minimum_required(VERSION 3.20)
project(containers LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(containers main.cpp
    array.hpp vector.hpp deque.hpp forward_list.hpp map.hpp unordered_map.hpp ring_buffer.hpp)

find_package(Threads REQUIRED)
target_link_libraries(containers PRIVATE Threads::Threads)

if(MSVC)
    target_compile_options(containers PRIVATE /W4 /permissive-)
else()
    target_compile_options(containers PRIVATE -Wall -Wextra)
endif()
