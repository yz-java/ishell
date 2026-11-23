#!/usr/bin/env bash
#
# 编译与 ishell 所用 Qt 匹配的 fcitx 平台输入法插件。
#
# 用法：
#   ./packaging/build-fcitx-qt5.sh <qt-prefix> [build-dir]
#
# 输出最后一行是编译好的 libfcitxplatforminputcontextplugin.so 绝对路径。
# fcitx-qt5 源码会下载并缓存到 <build-dir>/_deps，编译目录为
# <build-dir>/fcitx-qt5-build；源码已缓存时后续构建无需联网。

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
QT_PREFIX="${1:-}"
if [[ -z "$QT_PREFIX" ]]; then
  echo "用法：$0 <qt-prefix> [build-dir]" >&2
  exit 1
fi
BUILD_DIR="${2:-$ROOT_DIR/build-deb}"

VERSION="1.2.7"
TARBALL_URL="https://github.com/fcitx/fcitx-qt5/archive/refs/tags/${VERSION}.tar.gz"
TARBALL_SHA256="4c1c5e4f9c9067f7274a23411599f8510f52d4fa892c87af63466ec806667823"

DEPS_DIR="$BUILD_DIR/_deps"
SRC_DIR="$DEPS_DIR/fcitx-qt5-$VERSION"
TARBALL="$DEPS_DIR/fcitx-qt5-$VERSION.tar.gz"
PLUGIN_BUILD_DIR="$BUILD_DIR/fcitx-qt5-build"
PLUGIN_SO="$PLUGIN_BUILD_DIR/libfcitxplatforminputcontextplugin.so"

for tool in cmake tar sha256sum; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "缺少工具：$tool" >&2
    exit 1
  fi
done

# 下载并解压源码；已解压则直接复用。
if [[ ! -d "$SRC_DIR/qt5/platforminputcontext" ]]; then
  if [[ ! -f "$TARBALL" ]]; then
    if ! command -v curl >/dev/null 2>&1; then
      echo "缺少 curl，无法下载 fcitx-qt5 源码" >&2
      exit 1
    fi
    echo "==> 下载 fcitx-qt5 $VERSION 源码" >&2
    mkdir -p "$DEPS_DIR"
    curl -fsSL --retry 2 -o "$TARBALL.part" "$TARBALL_URL"
    mv "$TARBALL.part" "$TARBALL"
  fi
  echo "$TARBALL_SHA256  $TARBALL" | sha256sum -c - >&2
  tar -xzf "$TARBALL" -C "$DEPS_DIR"
fi

if [[ ! -f "$SRC_DIR/qt5/platforminputcontext/qfcitxplatforminputcontext.cpp" ]]; then
  echo "fcitx-qt5 源码不完整：$SRC_DIR" >&2
  exit 1
fi

echo "==> 使用 Qt 前缀 $QT_PREFIX 编译 fcitx 插件" >&2
cmake -S "$ROOT_DIR/packaging/fcitx-qt5" -B "$PLUGIN_BUILD_DIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$QT_PREFIX" \
  -DFCITX_QT5_SOURCE_DIR="$SRC_DIR/qt5/platforminputcontext" >&2
cmake --build "$PLUGIN_BUILD_DIR" -j"$(nproc)" >&2

if [[ ! -f "$PLUGIN_SO" ]]; then
  echo "编译失败，未生成 $PLUGIN_SO" >&2
  exit 1
fi
printf '%s\n' "$PLUGIN_SO"
