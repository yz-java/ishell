cmake_minimum_required(VERSION 3.5)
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


# 需要 VNC 时配置 -DWITH_LIBVNCSERVER=ON；
# 需要 RDP 时配置 -DWITH_FREERDP=ON。
option(WITH_LIBVNCSERVER
       "Enable VNC support (requires LibVNCServer)" ON)
option(WITH_FREERDP
       "Enable RDP support (requires FreeRDP 3 and WinPR)" ON)

find_package(QT NAMES Qt6 Qt5 COMPONENTS Widgets Concurrent Sql Network SerialPort REQUIRED)
find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Widgets Concurrent Sql Network SerialPort REQUIRED)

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
  list(APPEND target_link_libraries_flags "pthread" "rt")
ENDIF ()

find_package(OpenSSL REQUIRED)

find_package(Libssh2 CONFIG REQUIRED)

if(WITH_LIBVNCSERVER)
  find_package(LibVNCServer CONFIG REQUIRED)
  message(STATUS "VNC support: enabled (LibVNCServer)")
else()
  message(STATUS "VNC support: disabled "
                 "(use -DWITH_LIBVNCSERVER=ON to enable)")
endif()

if(WITH_FREERDP)
  find_package(FreeRDP CONFIG REQUIRED)
  find_package(WinPR CONFIG REQUIRED)
  get_filename_component(_freerdp_prefix
                         "${FreeRDP_DIR}/../.." ABSOLUTE)
  find_library(FREERDP_CLIENT_LIBRARY
               NAMES freerdp-client3 freerdp-client2
               HINTS "${_freerdp_prefix}/lib")
  if(NOT FREERDP_CLIENT_LIBRARY)
    message(FATAL_ERROR
            "已启用 WITH_FREERDP，但找不到 freerdp-client3 / "
            "freerdp-client2 库")
  endif()
  message(STATUS "RDP support: enabled (FreeRDP "
                 "${FreeRDP_VERSION_MAJOR}.${FreeRDP_VERSION_MINOR}."
                 "${FreeRDP_VERSION_REVISION})")
else()
  message(STATUS "RDP support: disabled "
                 "(use -DWITH_FREERDP=ON to enable)")
endif()

FILE(GLOB SRC_LIST_CPP *.c *.cpp *.h components/*.h)

# VNC 实现依赖 rfbclient，关闭时不要把相关源码加进目标。
if(NOT WITH_LIBVNCSERVER)
  foreach(_vnc_source
          vncclient.cpp
          vncclient.h
          vncconsole.cpp
          vncconsole.h
          vncviewerwidget.cpp
          vncviewerwidget.h)
    list(REMOVE_ITEM SRC_LIST_CPP "${PROJECT_SOURCE_DIR}/${_vnc_source}")
  endforeach()
endif()

# RDP 实现依赖 FreeRDP；关闭时不要把相关源码加进目标。
if(NOT WITH_FREERDP)
  foreach(_rdp_source
          rdpclient.cpp
          rdpclient.h
          rdpviewerwidget.cpp
          rdpviewerwidget.h
          rdpconsole.cpp
          rdpconsole.h)
    list(REMOVE_ITEM SRC_LIST_CPP "${PROJECT_SOURCE_DIR}/${_rdp_source}")
  endforeach()
endif()

file(GLOB_RECURSE QRC_SOURCE_FILES ${PROJECT_SOURCE_DIR}/*.qrc)

file(GLOB UI_SOURCE_FILES ${PROJECT_SOURCE_DIR}/*.ui components/*.ui)

AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/components SRC_LIST_CPP)
AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/db SRC_LIST_CPP)
AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/utils SRC_LIST_CPP)

if(WITH_LIBVNCSERVER OR WITH_FREERDP)
  find_package(Qt${QT_VERSION_MAJOR} COMPONENTS OpenGL REQUIRED)
  find_package(OpenGL REQUIRED)
  if(APPLE)
      list(APPEND target_link_libraries_flags "-framework OpenGL")
  elseif(UNIX)
      list(APPEND target_link_libraries_flags "GL")
  endif()
endif()

if(WITH_LIBVNCSERVER)
  list(APPEND target_link_libraries_flags "LibVNCServer::vncclient")
endif()

message(STATUS "target_link_libraries_flags ==> ${target_link_libraries_flags}")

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

if(WITH_LIBVNCSERVER)
  target_compile_definitions(${PROJECT_NAME} PRIVATE WITH_LIBVNCSERVER)
endif()

if(WITH_FREERDP)
  target_compile_definitions(${PROJECT_NAME} PRIVATE WITH_FREERDP)
endif()

set_target_properties(${PROJECT_NAME} PROPERTIES BUILD_RPATH "$ORIGIN/lib")

target_link_libraries( 
  ${PROJECT_NAME} PRIVATE  
  Qt${QT_VERSION_MAJOR}::Widgets 
  Qt${QT_VERSION_MAJOR}::Core  
  Qt${QT_VERSION_MAJOR}::Gui 
  Qt${QT_VERSION_MAJOR}::Sql
  Qt${QT_VERSION_MAJOR}::Network
  Qt${QT_VERSION_MAJOR}::Concurrent
  Qt${QT_VERSION_MAJOR}::SerialPort
  libssh2::libssh2
  OpenSSL::SSL OpenSSL::Crypto
  ishell_terminal
  ${target_link_libraries_flags}
)

if(WITH_LIBVNCSERVER OR WITH_FREERDP)
  target_link_libraries(${PROJECT_NAME} PRIVATE Qt${QT_VERSION_MAJOR}::OpenGL)
endif()

if(WITH_FREERDP)
  # vcpkg 的静态 FreeRDP 带 LTO，gold 链接器处理这类库时会缺 __cpu_model；
  # 这里固定用 bfd 链接 ishell。bfd 默认串行跑 LTO 后端，一次链接要 20s 以上；
  # -flto=auto 让 GCC 把 LTO 后端按 CPU 数并行编译，通常能压到 3s 左右。
  # 只对 GNU/Linux 生效，不影响其他平台。
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
     CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    if(NOT CMAKE_CXX_COMPILER_VERSION VERSION_LESS 10)
      set(ISHELL_LTO_JOBS_FLAG "-flto=auto")
    else()
      # 老版本 GCC 没有 -flto=auto，退回按 CPU 数指定并行度。
      include(ProcessorCount)
      ProcessorCount(ISHELL_LTO_JOBS)
      if(ISHELL_LTO_JOBS GREATER 0)
        set(ISHELL_LTO_JOBS_FLAG "-flto=${ISHELL_LTO_JOBS}")
      else()
        set(ISHELL_LTO_JOBS_FLAG "")
      endif()
    endif()
    set_property(TARGET ${PROJECT_NAME} APPEND_STRING
                 PROPERTY LINK_FLAGS
                 " -fuse-ld=bfd ${ISHELL_LTO_JOBS_FLAG}")
  endif()
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Linux 下 FreeRDP 以静态库形式提供，各组件互相引用，需要用 --start-group
    # 让链接器反复解析直到符号收敛。
    target_link_libraries(${PROJECT_NAME} PRIVATE
      -Wl,--start-group
      freerdp
      winpr
      rdpsnd-common
      remdesk-common
      ${FREERDP_CLIENT_LIBRARY}
      -Wl,--end-group
    )
  else()
    # Windows / macOS 的 vcpkg 包是动态库：rdpsnd-common、remdesk-common 已经
    # 编进 freerdp3.dll，没有独立的导入库；-Wl,--start-group 是 GNU ld 专有参数，
    # 传给 MSVC 只会得到 LNK4044 警告并被忽略。这里直接链接导入目标即可。
    target_link_libraries(${PROJECT_NAME} PRIVATE
      freerdp
      winpr
      ${FREERDP_CLIENT_LIBRARY}
    )
  endif()
endif()


