cmake_minimum_required(VERSION 3.21)

project(es3c28p-card-manager VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)

qt_add_executable(es3c28p-card-manager
    src/main.cpp
    src/MainWindow.hpp
    src/MainWindow.cpp
    src/Fat32Image.hpp
    src/Fat32Image.cpp
    src/Theme.hpp
    src/Theme.cpp
)

target_include_directories(es3c28p-card-manager PRIVATE src)
target_link_libraries(es3c28p-card-manager PRIVATE Qt6::Widgets)
set_target_properties(es3c28p-card-manager PROPERTIES WIN32_EXECUTABLE TRUE)

qt_add_executable(es3c28p-card-tests
    tests/es3c28p-card-tests.cpp
    src/Fat32Image.hpp
    src/Fat32Image.cpp
)

target_include_directories(es3c28p-card-tests PRIVATE src)
target_link_libraries(es3c28p-card-tests PRIVATE Qt6::Core)
set_target_properties(es3c28p-card-tests PROPERTIES WIN32_EXECUTABLE FALSE)

if(MSVC)
    target_compile_options(es3c28p-card-manager PRIVATE /W4 /permissive- /utf-8)
    target_compile_options(es3c28p-card-tests PRIVATE /W4 /permissive- /utf-8)
endif()
