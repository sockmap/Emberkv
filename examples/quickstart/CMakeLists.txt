cmake_minimum_required(VERSION 3.21)
project(emberkv_quickstart LANGUAGES C)

find_package(emberkv 1.0 REQUIRED)

add_executable(quickstart main.c)
target_compile_options(quickstart PRIVATE /W4 /WX)
target_link_libraries(quickstart PRIVATE emberkv::emberkv)
