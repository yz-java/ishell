cmake_minimum_required(VERSION 3.5)
project(fcitxplatforminputcontextplugin CXX)

# 独立构建 fcitx-qt5 的 Qt 平台输入法插件。
#
# 发行版提供的 libfcitxplatforminputcontextplugin.so 是针对发行版 Qt（例如
# Ubuntu 22.04 的 Qt 5.15）编译的，Qt 会因主/次版本不匹配拒绝加载它；而
# ishell 的 deb 随包携带官方 Qt 5.12.12 运行库，因此必须用同一套 Qt 重新
# 编译该插件才能使用 fcitx / 搜狗输入法。
#
# 源码目录通过 -DFCITX_QT5_SOURCE_DIR=<fcitx-qt5>/qt5/platforminputcontext
# 指定，下载与缓存由 packaging/build-fcitx-qt5.sh 负责。

set(FCITX_QT5_SOURCE_DIR "" CACHE PATH
    "fcitx-qt5 源码中的 qt5/platforminputcontext 目录")
if(NOT FCITX_QT5_SOURCE_DIR)
  message(FATAL_ERROR
    "需要 -DFCITX_QT5_SOURCE_DIR=<fcitx-qt5>/qt5/platforminputcontext")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt5 COMPONENTS Core Gui DBus REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(XKB xkbcommon REQUIRED)

set(plugin_SRCS
  "${FCITX_QT5_SOURCE_DIR}/fcitxinputcontextproxy.cpp"
  "${FCITX_QT5_SOURCE_DIR}/fcitxqtdbustypes.cpp"
  "${FCITX_QT5_SOURCE_DIR}/fcitxwatcher.cpp"
  "${FCITX_QT5_SOURCE_DIR}/qfcitxplatforminputcontext.cpp"
  "${FCITX_QT5_SOURCE_DIR}/main.cpp"
  "${FCITX_QT5_SOURCE_DIR}/qtkey.cpp"
)

set_source_files_properties(
  "${FCITX_QT5_SOURCE_DIR}/org.fcitx.Fcitx.InputContext.xml"
  PROPERTIES INCLUDE fcitxqtdbustypes.h)
set_source_files_properties(
  "${FCITX_QT5_SOURCE_DIR}/org.fcitx.Fcitx.InputContext1.xml"
  PROPERTIES INCLUDE fcitxqtdbustypes.h)
set_source_files_properties(
  "${FCITX_QT5_SOURCE_DIR}/org.fcitx.Fcitx.InputMethod.xml"
  PROPERTIES INCLUDE fcitxqtdbustypes.h)
set_source_files_properties(
  "${FCITX_QT5_SOURCE_DIR}/org.fcitx.Fcitx.InputMethod1.xml"
  PROPERTIES INCLUDE fcitxqtdbustypes.h)

qt5_add_dbus_interface(plugin_SRCS
  "${FCITX_QT5_SOURCE_DIR}/org.fcitx.Fcitx.InputContext.xml"
  inputcontextproxy)
qt5_add_dbus_interface(plugin_SRCS
  "${FCITX_QT5_SOURCE_DIR}/org.fcitx.Fcitx.InputContext1.xml"
  inputcontext1proxy)
qt5_add_dbus_interface(plugin_SRCS
  "${FCITX_QT5_SOURCE_DIR}/org.fcitx.Fcitx.InputMethod.xml"
  inputmethodproxy)
qt5_add_dbus_interface(plugin_SRCS
  "${FCITX_QT5_SOURCE_DIR}/org.fcitx.Fcitx.InputMethod1.xml"
  inputmethod1proxy)

add_library(fcitxplatforminputcontextplugin MODULE ${plugin_SRCS})
target_include_directories(fcitxplatforminputcontextplugin PRIVATE
  ${CMAKE_CURRENT_BINARY_DIR}
  ${FCITX_QT5_SOURCE_DIR}
  ${Qt5Gui_PRIVATE_INCLUDE_DIRS}
  ${XKB_INCLUDE_DIRS})
target_link_libraries(fcitxplatforminputcontextplugin
  Qt5::Core
  Qt5::Gui
  Qt5::DBus
  ${XKB_LIBRARIES}
  X11)
