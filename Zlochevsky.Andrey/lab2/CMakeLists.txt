cmake_minimum_required(VERSION 3.16)
project(wolf_and_kid LANGUAGES CXX)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)
find_package(Threads REQUIRED)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

file(GLOB root_sources CONFIGURE_DEPENDS "*.cpp")
file(GLOB_RECURSE sources CONFIGURE_DEPENDS "src/*.cpp")
list(APPEND sources ${root_sources})
set(transports ${sources})
list(FILTER transports INCLUDE REGEX "/conn_[^/]+\\.cpp$")
list(REMOVE_ITEM sources ${transports})

# Build the GUI and session once. Each transport supplies its own makeConnection().
add_library(game_common OBJECT ${sources})
target_include_directories(game_common PUBLIC src src/ipc)
target_compile_options(game_common PUBLIC -Wall -Wextra -Werror)
target_link_libraries(game_common PUBLIC Qt${QT_VERSION_MAJOR}::Widgets Threads::Threads rt)

foreach(transport IN LISTS transports)
    get_filename_component(name "${transport}" NAME_WE)
    string(REGEX REPLACE "^conn_" "host_" target "${name}")
    add_executable("${target}" "${transport}")
    target_link_libraries("${target}" PRIVATE game_common)
endforeach()
