#!/usr/bin/env bash
#
# 构建 Release 版本并打成 Ubuntu/Debian 可安装的 .deb。
#
# 用法：
#   ./packaging/build-deb.sh
#   BUILD_DIR=/path/to/build DIST_DIR=/path/to/dist ./packaging/build-deb.sh
#   CMAKE_PREFIX_PATH=/path/to/Qt/5.12.12/gcc_64 ./packaging/build-deb.sh
#
# 说明：除 glibc / libstdc++ / 显卡驱动外，Qt 运行库、Qt 插件、ICU、X11/xcb
# 等依赖全部随包携带；libssh2 / OpenSSL / libvterm 在构建时静态链接。
# 另外会按构建所用 Qt 编译 fcitx 输入法插件，保证搜狗等 fcitx 输入法可用。

set -euo pipefail
umask 022

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build-deb}"
DIST_DIR="${DIST_DIR:-$ROOT_DIR/dist}"

for tool in cmake dpkg-deb patchelf strip gzip; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "缺少打包工具：$tool" >&2
    exit 1
  fi
done

# 发布包使用 appversion.h 中的版本号；开发构建不指定 -DISHELL_VERSION 时，
# CMake 默认使用当前 git 提交号。
if [[ -n "${ISHELL_VERSION:-}" ]]; then
  VERSION="$ISHELL_VERSION"
else
  VERSION="$(sed -n 's/^#define ISHELL_VERSION "\([^"]*\)"/\1/p' \
    "$ROOT_DIR/appversion.h" | head -n1)"
fi
if [[ -z "$VERSION" ]]; then
  echo "无法从 appversion.h 读取 ISHELL_VERSION" >&2
  exit 1
fi

ARCH="$(dpkg --print-architecture)"
PKG_NAME="ishell"
DEB_REVISION="${DEB_REVISION:-2}"
DEB_VERSION="${VERSION}-${DEB_REVISION}"
STAGE_DIR="$DIST_DIR/stage"
DEB_FILE="$DIST_DIR/${PKG_NAME}_${DEB_VERSION}_${ARCH}.deb"

MAINTAINER_NAME="$(git -C "$ROOT_DIR" config user.name 2>/dev/null || true)"
MAINTAINER_EMAIL="$(git -C "$ROOT_DIR" config user.email 2>/dev/null || true)"
[[ -n "$MAINTAINER_NAME" ]] || MAINTAINER_NAME="yangzhao"
[[ -n "$MAINTAINER_EMAIL" ]] || MAINTAINER_EMAIL="yangzhaojava@gmail.com"
MAINTAINER="$MAINTAINER_NAME <$MAINTAINER_EMAIL>"

echo "==> 构建 ishell $VERSION (Release)"
# VNC 在 CMake 中默认关闭；发布包保持原有的 VNC 能力，这里显式打开。
CMAKE_ARGS=(-DCMAKE_BUILD_TYPE=Release -DISHELL_VERSION="$VERSION"
  -DWITH_LIBVNCSERVER=ON)
if [[ -n "${CMAKE_PREFIX_PATH:-}" ]]; then
  CMAKE_ARGS+=(-DCMAKE_PREFIX_PATH="$CMAKE_PREFIX_PATH")
elif [[ -f "$ROOT_DIR/build/CMakeCache.txt" ]]; then
  # 复用开发构建已经找到的 Qt5 路径，避免干净的打包目录找不到 Qt。
  QT5_DIR_CACHE="$(sed -n 's/^Qt5_DIR:[^=]*=//p' "$ROOT_DIR/build/CMakeCache.txt" | head -n1)"
  if [[ -n "$QT5_DIR_CACHE" ]]; then
    QT5_PREFIX="$(dirname "$(dirname "$(dirname "$QT5_DIR_CACHE")")")"
    CMAKE_ARGS+=(-DQt5_DIR="$QT5_DIR_CACHE" -DCMAKE_PREFIX_PATH="$QT5_PREFIX")
  fi
fi
cmake -S "$ROOT_DIR" -B "$BUILD_DIR" "${CMAKE_ARGS[@]}"
cmake --build "$BUILD_DIR" -j"$(nproc)"

if [[ ! -x "$BUILD_DIR/ishell" ]]; then
  echo "构建产物不存在：$BUILD_DIR/ishell" >&2
  exit 1
fi

# 从构建缓存里取 Qt 安装前缀，用来收集插件；不依赖系统是否装有 Qt。
QT5_DIR_CACHE="$(sed -n 's/^Qt5_DIR:[^=]*=//p' "$BUILD_DIR/CMakeCache.txt" | head -n1)"
if [[ -z "$QT5_DIR_CACHE" ]]; then
  echo "无法从 $BUILD_DIR/CMakeCache.txt 读取 Qt5_DIR" >&2
  exit 1
fi
QT5_PREFIX="$(dirname "$(dirname "$(dirname "$QT5_DIR_CACHE")")")"
QT5_LIBS="$QT5_PREFIX/lib"
QT5_PLUGINS="$QT5_PREFIX/plugins"
# 官方 Qt 安装与发行版 Qt 的库/插件目录布局不同，优先问 Qt 自己。
if [[ -x "$QT5_PREFIX/bin/qmake" ]]; then
  QT5_LIBS="$("$QT5_PREFIX/bin/qmake" -query QT_INSTALL_LIBS 2>/dev/null ||
    echo "$QT5_LIBS")"
  QT5_PLUGINS="$("$QT5_PREFIX/bin/qmake" -query QT_INSTALL_PLUGINS 2>/dev/null ||
    echo "$QT5_PLUGINS")"
fi
if [[ ! -d "$QT5_PLUGINS" ]]; then
  echo "Qt 插件目录不存在：$QT5_PLUGINS" >&2
  exit 1
fi
echo "==> Qt 运行时：$QT5_PREFIX（插件：$QT5_PLUGINS）"

# 发行版自带的 fcitx Qt 插件是针对发行版 Qt（如 5.15）编译的，Qt 5.12
# 运行时会因版本不匹配拒绝加载。这里用同一套 Qt 从源码编译一份。
QT5_VERSION="$("$QT5_PREFIX/bin/qmake" -query QT_VERSION 2>/dev/null || true)"
QT5_VERSION="${QT5_VERSION:-unknown}"
echo "==> 构建 fcitx 输入法插件（Qt $QT5_VERSION）"
FCITX_PLUGIN="$(bash "$ROOT_DIR/packaging/build-fcitx-qt5.sh" \
  "$QT5_PREFIX" "$BUILD_DIR")"

APP_DIR="$STAGE_DIR/usr/lib/ishell"
APP_LIB_DIR="$APP_DIR/lib"
APP_PLUGIN_DIR="$APP_DIR/plugins"

# 随包携带所有非系统依赖。glibc 家族和显卡驱动栈必须使用目标机版本，
# 其余（Qt、ICU、X11/xcb、字体、SQLite、VNC 等）全部复制进包里。
is_system_library() {
  case "$1" in
    linux-vdso.so.*|ld-linux*.so.*|libc.so.*|libm.so.*|libmvec.so.*|\
    libdl.so.*|libpthread.so.*|librt.so.*|libresolv.so.*|libutil.so.*|\
    libanl.so.*|libnss_*|libthread_db.so.*|libBrokenLocale.so.*|\
    libGL.so.*|libGLX.so.*|libGLdispatch.so.*|libOpenGL.so.*|\
    libEGL.so.*|libdrm.so.*|libgbm.so.*|libnvidia-*|libcuda.so.*|\
    libvdpau*|libva.so.*|libva-*)
      return 0
      ;;
  esac
  return 1
}

copy_plugin() {
  local category="$1" name="$2"
  local src="$QT5_PLUGINS/$category/$name"
  if [[ ! -f "$src" ]]; then
    echo "警告：跳过不存在的 Qt 插件 $category/$name" >&2
    return 0
  fi
  install -D -m755 "$src" "$APP_PLUGIN_DIR/$category/$name"
  PLUGIN_SOURCES+=("$src")
}

# 从 ELF 的依赖关系做广度优先收集，目标文件统一按 SONAME 命名。
# 队列里始终是构建机上的原始路径，避免暂存目录里尚未补全的库让 ldd
# 回退到系统 Qt；LD_LIBRARY_PATH 再强制优先使用构建时的 Qt。
collect_dependencies() {
  local -a queue=("$@")
  local -A seen=()
  local item soname path dest
  while ((${#queue[@]} > 0)); do
    item="${queue[0]}"
    queue=("${queue[@]:1}")
    while read -r soname path; do
      [[ -n "$soname" ]] || continue
      if is_system_library "$soname"; then
        continue
      fi
      dest="$APP_LIB_DIR/$soname"
      if [[ -n "${seen[$soname]:-}" ]]; then
        continue
      fi
      if [[ ! -f "$path" ]]; then
        echo "警告：找不到依赖 $soname（来自 $item）" >&2
        continue
      fi
      seen[$soname]=1
      cp -Lf "$path" "$dest"
      chmod 755 "$dest"
      queue+=("$path")
    done < <(LD_LIBRARY_PATH="$QT5_LIBS${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
      ldd "$item" 2>/dev/null | awk '
        $2 == "=>" && $3 ~ /^\// { print $1, $3 }
        $1 ~ /^\// { n = split($1, parts, "/"); print parts[n], $1 }
      ')
  done
}

echo "==> 准备打包目录（随包携带全部依赖库）"
rm -rf "$STAGE_DIR"
install -d -m755 \
  "$STAGE_DIR/DEBIAN" \
  "$STAGE_DIR/usr/bin" \
  "$APP_LIB_DIR" \
  "$APP_PLUGIN_DIR" \
  "$STAGE_DIR/usr/share/applications" \
  "$STAGE_DIR/usr/share/doc/$PKG_NAME" \
  "$STAGE_DIR/usr/share/pixmaps"

install -m755 "$BUILD_DIR/ishell" "$APP_DIR/ishell"
# /usr/bin/ishell 指向真正的二进制，qt.conf 需要与二进制同目录。
ln -sfn ../lib/ishell/ishell "$STAGE_DIR/usr/bin/ishell"

cat > "$APP_DIR/qt.conf" <<'QTCONF'
[Paths]
Prefix = .
Plugins = plugins
Libraries = lib
QTCONF

# Qt 运行时插件：xcb 平台、OpenGL 集成、SQLite 驱动、图片格式和中文输入法。
PLUGIN_SOURCES=()
copy_plugin platforms libqxcb.so
copy_plugin platforms libqoffscreen.so
copy_plugin xcbglintegrations libqxcb-glx-integration.so
copy_plugin xcbglintegrations libqxcb-egl-integration.so
copy_plugin sqldrivers libqsqlite.so
copy_plugin platforminputcontexts libcomposeplatforminputcontextplugin.so
# fcitx（搜狗、小企鹅等）插件由 build-fcitx-qt5.sh 按当前 Qt 编译。
install -D -m755 "$FCITX_PLUGIN" \
  "$APP_PLUGIN_DIR/platforminputcontexts/libfcitxplatforminputcontextplugin.so"
PLUGIN_SOURCES+=("$FCITX_PLUGIN")
if [[ -d "$QT5_PLUGINS/imageformats" ]]; then
  install -d -m755 "$APP_PLUGIN_DIR/imageformats"
  while IFS= read -r -d '' src; do
    install -m755 "$src" "$APP_PLUGIN_DIR/imageformats/"
    PLUGIN_SOURCES+=("$src")
  done < <(find "$QT5_PLUGINS/imageformats" -maxdepth 1 \
    -type f -name '*.so' -print0)
fi

echo "==> 收集依赖库"
# Qt 的 xcb 平台插件通过 dlopen 使用 Xcursor，它不出现在 DT_NEEDED 里。
EXTRA_SOURCES=()
xcursor_path="$(ldconfig -p 2>/dev/null |
  awk '$1 == "libXcursor.so.1" { print $NF; exit }')"
if [[ -n "$xcursor_path" && -f "$xcursor_path" ]]; then
  cp -Lf "$xcursor_path" "$APP_LIB_DIR/libXcursor.so.1"
  chmod 755 "$APP_LIB_DIR/libXcursor.so.1"
  EXTRA_SOURCES+=("$xcursor_path")
fi
collect_dependencies "$BUILD_DIR/ishell" "${PLUGIN_SOURCES[@]}" \
  "${EXTRA_SOURCES[@]}"
if [[ ! -f "$APP_LIB_DIR/libQt5Core.so.5" ]]; then
  echo "依赖收集失败：libQt5Core.so.5 未随包携带" >&2
  exit 1
fi

# 去掉构建机路径，改为相对 $ORIGIN 的查找；解包到任意目录都能运行。
strip --strip-unneeded "$APP_DIR/ishell" 2>/dev/null || true
find "$APP_LIB_DIR" -maxdepth 1 -type f -name '*.so*' \
  -exec strip --strip-unneeded {} + 2>/dev/null || true
find "$APP_PLUGIN_DIR" -type f -name '*.so' \
  -exec strip --strip-unneeded {} + 2>/dev/null || true

patchelf --set-rpath '$ORIGIN/lib' "$APP_DIR/ishell"
while IFS= read -r -d '' lib; do
  patchelf --set-rpath '$ORIGIN' "$lib"
done < <(find "$APP_LIB_DIR" -maxdepth 1 -type f -name '*.so*' -print0)
while IFS= read -r -d '' plugin; do
  patchelf --set-rpath '$ORIGIN/../../lib' "$plugin"
done < <(find "$APP_PLUGIN_DIR" -type f -name '*.so' -print0)

echo "==> 随包库：$(find "$APP_LIB_DIR" -maxdepth 1 -type f | wc -l) 个，" \
  "Qt 插件：$(find "$APP_PLUGIN_DIR" -type f | wc -l) 个"

install -m644 "$ROOT_DIR/packaging/ishell.desktop" \
  "$STAGE_DIR/usr/share/applications/ishell.desktop"

# 提供 32~256 的 hicolor 图标；没有 ImageMagick 时退化为只装 256px。
if command -v convert >/dev/null 2>&1; then
  for size in 32 48 64 128 256; do
    install -d -m755 "$STAGE_DIR/usr/share/icons/hicolor/${size}x${size}/apps"
    convert "$ROOT_DIR/logo.png" -resize "${size}x${size}" \
      "$STAGE_DIR/usr/share/icons/hicolor/${size}x${size}/apps/ishell.png"
  done
  convert "$ROOT_DIR/logo.png" -resize 256x256 \
    "$STAGE_DIR/usr/share/pixmaps/ishell.png"
else
  install -d -m755 "$STAGE_DIR/usr/share/icons/hicolor/256x256/apps"
  install -m644 "$ROOT_DIR/logo.png" \
    "$STAGE_DIR/usr/share/icons/hicolor/256x256/apps/ishell.png"
  install -m644 "$ROOT_DIR/logo.png" "$STAGE_DIR/usr/share/pixmaps/ishell.png"
fi

echo "==> 写入文档和 Debian 元数据"
gzip -9 -n -c "$ROOT_DIR/README.md" \
  > "$STAGE_DIR/usr/share/doc/$PKG_NAME/README.md.gz"
chmod 644 "$STAGE_DIR/usr/share/doc/$PKG_NAME/README.md.gz"

{
  echo "Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/"
  echo "Upstream-Name: ishell"
  echo "Source: https://github.com/yz-java/ishell"
  echo
  echo "Files: *"
  echo "Copyright: 2026 yangzhao_java"
  echo "License: MIT"
  sed -e 's/^$/./' -e 's/^/ /' "$ROOT_DIR/LICENSE"
} > "$STAGE_DIR/usr/share/doc/$PKG_NAME/copyright"

# 随包的 fcitx 输入法插件来自 fcitx-qt5（BSD-3-Clause），单独列出版权声明。
FCITX_COPYING="$BUILD_DIR/_deps/fcitx-qt5-1.2.7/COPYING.BSD"
if [[ -f "$FCITX_COPYING" ]]; then
  {
    echo
    echo "Files: usr/lib/ishell/plugins/platforminputcontexts/libfcitxplatforminputcontextplugin.so"
    echo "Copyright: 2011-2017 CSSlayer <wengxt@gmail.com>"
    echo "Source: https://github.com/fcitx/fcitx-qt5"
    echo "License: BSD-3-clause"
    sed -e 's/^$/./' -e 's/^/ /' "$FCITX_COPYING"
  } >> "$STAGE_DIR/usr/share/doc/$PKG_NAME/copyright"
else
  echo "警告：找不到 $FCITX_COPYING，copyright 未包含 fcitx 插件声明" >&2
fi

{
  echo "ishell ($DEB_VERSION) jammy; urgency=medium"
  echo
  echo "  * Release $VERSION (packaging revision $DEB_REVISION)."
  echo "  * Bundle a Qt-compatible fcitx platform input context plugin."
  echo
  echo " -- $MAINTAINER  $(date -R)"
} | gzip -9 -n > "$STAGE_DIR/usr/share/doc/$PKG_NAME/changelog.Debian.gz"

cat > "$STAGE_DIR/DEBIAN/control" <<EOF
Package: $PKG_NAME
Version: $DEB_VERSION
Section: net
Priority: optional
Architecture: $ARCH
Installed-Size: $(du -sk "$STAGE_DIR/usr" | cut -f1)
Maintainer: $MAINTAINER
Homepage: https://github.com/yz-java/ishell
Depends: libc6 (>= 2.34), libgcc-s1, libstdc++6, libgl1, libegl1
Description: 本地终端、串口、SSH、SFTP 与 VNC 远程工作台
 ishell 是一个跨平台桌面工作台，把本地终端、串口终端、SSH 会话、
 SFTP/SCP 文件管理、VNC 远控和资产组织放进同一个窗口。
 .
 网络与渲染采用原生实现：libssh2 负责 SSH/SFTP/SCP，LibVNCServer
 负责 VNC，libvterm + QPainter 负责终端，不依赖 Qt WebEngine 或
 浏览器内核。
EOF

# 让桌面环境在安装/卸载后刷新菜单和图标缓存。
cat > "$STAGE_DIR/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
exit 0
EOF
cat > "$STAGE_DIR/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
exit 0
EOF
chmod 755 "$STAGE_DIR/DEBIAN/postinst" "$STAGE_DIR/DEBIAN/postrm"

(
  cd "$STAGE_DIR"
  find usr -type f -exec md5sum {} + | sort -k2 > DEBIAN/md5sums
)
chmod 644 "$STAGE_DIR/DEBIAN/control" "$STAGE_DIR/DEBIAN/md5sums"

if command -v desktop-file-validate >/dev/null 2>&1; then
  desktop-file-validate "$STAGE_DIR/usr/share/applications/ishell.desktop"
fi

echo "==> 生成 $DEB_FILE"
mkdir -p "$DIST_DIR"
rm -f "$DEB_FILE"
dpkg-deb --build --root-owner-group "$STAGE_DIR" "$DEB_FILE"
rm -rf "$STAGE_DIR"

dpkg-deb --info "$DEB_FILE"
echo
echo "完成：$DEB_FILE"
