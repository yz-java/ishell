cmake_minimum_required(VERSION 3.5)

# libvterm 0.3.3 (MIT) - https://www.leonerd.org.uk/code/libvterm/
# Only the library is built here; upstream bin/ and t/ are POSIX-only tools.

add_library(vterm_static STATIC
  src/encoding.c
  src/keyboard.c
  src/mouse.c
  src/parser.c
  src/pen.c
  src/screen.c
  src/state.c
  src/unicode.c
  src/vterm.c
)

# encoding/*.inc and fullwidth.inc are #included from src/, so src must be
# on the include path as well.
target_include_directories(vterm_static PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/src
)

set_target_properties(vterm_static PROPERTIES
  C_STANDARD 99
  C_STANDARD_REQUIRED ON
  POSITION_INDEPENDENT_CODE ON
)

if(MSVC)
  target_compile_options(vterm_static PRIVATE /W1)
else()
  target_compile_options(vterm_static PRIVATE -Wall -Wno-unused-parameter -Wno-sign-compare)
endif()
