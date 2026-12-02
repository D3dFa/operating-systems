cmake_minimum_required(VERSION 3.16)
project(wolf_and_kid LANGUAGES CXX)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)
find_package(Threads REQUIRED)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

file(GLOB sources CONFIGURE_DEPENDS "*.cpp")
file(GLOB transports CONFIGURE_DEPENDS "conn_*.cpp")
list(REMOVE_ITEM sources ${transports})

foreach(transport IN LISTS transports)
    get_filename_component(name "${transport}" NAME_WE)
    string(REGEX REPLACE "^conn_" "host_" target "${name}")
    add_executable("${target}" ${sources} "${transport}")
    target_compile_options("${target}" PRIVATE -Wall -Wextra -Werror)
    target_link_libraries("${target}" PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Threads::Threads rt)
endforeach()
