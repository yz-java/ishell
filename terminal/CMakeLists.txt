cmake_minimum_required(VERSION 3.5)

# This directory builds the native terminal component.  It can be used either
# as part of the ishell application (add_subdirectory(terminal)) or on its own
# (cmake -S terminal -B build-terminal).
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(ishell_terminal C CXX)
  # Sources are UTF-8 without a BOM; see the comment in the top-level
  # CMakeLists.txt.
  if(MSVC)
    add_compile_options(/utf-8)
  endif()
  set(CMAKE_INCLUDE_CURRENT_DIR ON)
  set(CMAKE_AUTOMOC ON)
  set(CMAKE_CXX_STANDARD 11)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  find_package(Qt5 COMPONENTS Widgets REQUIRED)
  set(QT_VERSION_MAJOR 5)
  add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../third_party/libvterm
                   ${CMAKE_CURRENT_BINARY_DIR}/libvterm)
else()
  if(NOT TARGET vterm_static)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../third_party/libvterm
                     ${CMAKE_CURRENT_BINARY_DIR}/libvterm)
  endif()
  if(NOT DEFINED QT_VERSION_MAJOR)
    set(QT_VERSION_MAJOR 5)
  endif()
endif()

add_library(ishell_terminal STATIC
  termwidget.cpp
  termwidget.h
  termpalette.h
  terminalsettings.cpp
  terminalsettings.h
  terminalsettingsdialog.cpp
  terminalsettingsdialog.h
  ptyprocess.cpp
  ptyprocess.h
)

target_include_directories(ishell_terminal PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ishell_terminal PUBLIC
  vterm_static
  Qt${QT_VERSION_MAJOR}::Widgets
)
if(UNIX AND NOT APPLE)
  # forkpty() lives in libutil on Linux.
  target_link_libraries(ishell_terminal PUBLIC util)
endif()
set_target_properties(ishell_terminal PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
)

# Demo / smoke-test application (no SSH required).
add_executable(term-demo
  demo/main.cpp
)
target_include_directories(term-demo PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(term-demo PRIVATE
  ishell_terminal
  Qt${QT_VERSION_MAJOR}::Widgets
)
if(UNIX AND NOT APPLE)
  target_link_libraries(term-demo PRIVATE util)
endif()
