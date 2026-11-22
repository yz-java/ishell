cmake_minimum_required(VERSION 3.5)
if(WIN32)
  set(CMAKE_TOOLCHAIN_FILE D:/vcpkg/scripts/buildsystems/vcpkg.cmake)
elseif(APPLE)
  set(CMAKE_TOOLCHAIN_FILE /Users/yangzhao/Desktop/my_project/vcpkg/scripts/buildsystems/vcpkg.cmake)
elseif(UNIX)
 set(CMAKE_TOOLCHAIN_FILE /home/yangzhao/project/vcpkg/scripts/buildsystems/vcpkg.cmake)
endif(WIN32)

project(ishell)

# 版本号：命令行 -DISHELL_VERSION=... 或环境变量 ISHELL_VERSION 优先；
# 两者都没有时使用当前 git 提交的短哈希，便于从 About 对话框直接定位构建。
# 发布打包脚本会显式传入 appversion.h 中的版本号。
set(ISHELL_GIT_COMMIT "")
set(ISHELL_GIT_RESULT "1")
if(DEFINED ISHELL_VERSION AND NOT "${ISHELL_VERSION}" STREQUAL "")
  # 使用调用方指定的版本。
elseif(DEFINED ENV{ISHELL_VERSION} AND NOT "$ENV{ISHELL_VERSION}" STREQUAL "")
  set(ISHELL_VERSION "$ENV{ISHELL_VERSION}")
else()
  find_package(Git QUIET)
  if(GIT_EXECUTABLE)
    execute_process(
      COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
      OUTPUT_VARIABLE ISHELL_GIT_COMMIT
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET
      RESULT_VARIABLE ISHELL_GIT_RESULT)
  endif()
  if(ISHELL_GIT_RESULT STREQUAL "0" AND
     NOT "${ISHELL_GIT_COMMIT}" STREQUAL "")
    set(ISHELL_VERSION "${ISHELL_GIT_COMMIT}")
  else()
    set(ISHELL_VERSION "unknown")
    message(WARNING
      "无法获取 git 提交号，ISHELL_VERSION 回退为 unknown；"
      "可用 -DISHELL_VERSION=... 指定版本")
  endif()
endif()
message(STATUS "ishell version: ${ISHELL_VERSION}")

# Sources are stored as UTF-8 without a BOM.  Without /utf-8, MSVC decodes them
# with the system ANSI code page (for example 936/GBK) which breaks non-ASCII
# string literals (C4819, then "C2001: newline in constant").  /utf-8 also sets
# the execution charset to UTF-8, which is what Qt's tr()/QString expect.
if(MSVC)
  add_compile_options(/utf-8)
endif()

set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} "${CMAKE_SOURCE_DIR}/cmake/Modules/")

find_package(QT NAMES Qt6 Qt5 COMPONENTS Widgets Concurrent Sql Network OpenGL SerialPort REQUIRED)
find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Widgets Concurrent Sql Network OpenGL SerialPort REQUIRED)

add_subdirectory(third_party/libvterm)
add_subdirectory(terminal)

IF (WIN32)
  MESSAGE(STATUS "Now is windows")
  set(executable_flag "WIN32" "app_win32.rc")
  list(APPEND target_link_libraries_flags "ws2_32")
ELSEIF (APPLE)
  MESSAGE(STATUS "Now is Apple systens.")
ELSEIF (UNIX)
  MESSAGE(STATUS "Now is UNIX-like OS's.")
  set(target_link_libraries_flags )
  list(APPEND target_link_libraries_flags "pthread" "X11" "-lXext" "-lXcursor" "rt")
ENDIF ()

find_package(OpenSSL REQUIRED)
# find_package(SDL2 REQUIRED)
# message(STATUS "SDL2_INCLUDE_DIR ==> ${SDL2_INCLUDE_DIRS}")
# message(STATUS "SDL2_LIBRARIES ==> ${SDL2_LIBRARIES}")
# include_directories(${SDL2_INCLUDE_DIRS})
# link_libraries(${SDL2_LIBRARIES})


find_package(Libssh2 CONFIG REQUIRED)
#include_directories(${Libssh2_INCLUDE_DIR})
#link_directories(${Libssh2_LIBRARY_DIR})
message(STATUS "Libssh2_INCLUDE_DIR ==> ${Libssh2_INCLUDE_DIRS}")
message(STATUS "Libssh2_LIBRARY_DIR ==> ${Libssh2_LIBRARIES}")

find_package(LibVNCServer CONFIG REQUIRED)

FILE(GLOB SRC_LIST_CPP *.c *.cpp *.h components/*.h)

file(GLOB_RECURSE QRC_SOURCE_FILES ${PROJECT_SOURCE_DIR}/*.qrc)

file(GLOB UI_SOURCE_FILES ${PROJECT_SOURCE_DIR}/*.ui components/*.ui)

AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/components SRC_LIST_CPP)
AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/db SRC_LIST_CPP)
AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/utils SRC_LIST_CPP)

find_package(OpenGL REQUIRED)
list(APPEND target_link_libraries_flags "LibVNCServer::vncclient")
if(APPLE)
    list(APPEND target_link_libraries_flags "-framework OpenGL")
elseif(UNIX)
    list(APPEND target_link_libraries_flags "GL")
endif()

message(STATUS "target_link_libraries_flags ==> ${target_link_libraries_flags}")
if(APPLE)
elseif(UNIX)
  # find_package(FreeRDP CONFIG REQUIRED)
  # message(STATUS "FreeRDP_INCLUDE_DIR is ${FreeRDP_INCLUDE_DIR}")
  # include_directories(${FreeRDP_INCLUDE_DIR})
  # link_libraries(freerdp3)
  # find_package(WinPR CONFIG REQUIRED)
  # message(STATUS "WinPR_INCLUDE_DIR is ${WinPR_INCLUDE_DIR}")
  # include_directories(${WinPR_INCLUDE_DIR})
  # link_libraries(winpr3)
  # list(APPEND SRC_LIST_CPP xfree-rdp/xf_client.h xfree-rdp/xfreerdp.h)
  # aux_source_directory(${PROJECT_SOURCE_DIR}/xfree-rdp SRC_LIST_CPP)
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Release")
    add_definitions(-DQT_NO_DEBUG_OUTPUT)
    # SET(CMAKE_BUILD_WITH_INSTALL_RPATH TRUE) 
    # SET(CMAKE_INSTALL_RPATH "\${ORIGIN}/lib")
endif()

ADD_EXECUTABLE(
  ${PROJECT_NAME} ${executable_flag}
  ${SRC_LIST_CPP}
  ${UI_SOURCE_FILES}
  ${QRC_SOURCE_FILES}
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
  ISHELL_VERSION="${ISHELL_VERSION}")

if(WIN32)
  target_compile_definitions(${PROJECT_NAME} PRIVATE  WIN32_LEAN_AND_MEAN)
endif()
# if(FreeRDP_FOUND)
# message(STATUS "support xfreerdp")
# target_compile_definitions(${PROJECT_NAME} PRIVATE  XFREE_RDP)
# endif()

set_target_properties(${PROJECT_NAME} PROPERTIES BUILD_RPATH "$ORIGIN/lib")

target_link_libraries( 
  ${PROJECT_NAME} PRIVATE  
  Qt${QT_VERSION_MAJOR}::Widgets 
  Qt${QT_VERSION_MAJOR}::Core  
  Qt${QT_VERSION_MAJOR}::Gui 
  Qt${QT_VERSION_MAJOR}::Sql
  Qt${QT_VERSION_MAJOR}::Network
  Qt${QT_VERSION_MAJOR}::Concurrent
  Qt${QT_VERSION_MAJOR}::OpenGL
  Qt${QT_VERSION_MAJOR}::SerialPort
  # $<IF:$<TARGET_EXISTS:Libssh2::libssh2_shared>,Libssh2::libssh2_shared,Libssh2::libssh2_static>
  libssh2::libssh2
  OpenSSL::SSL OpenSSL::Crypto
  ishell_terminal
  ${target_link_libraries_flags}
)


