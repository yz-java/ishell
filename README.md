# ishell

ishell 是一个面向开发和运维的桌面连接工具。在同一个窗口里管理服务器和串口设备，打开本地终端、SSH 或远程桌面，也可以直接浏览和传输远程文件。

项目使用 C++11 和 Qt Widgets。终端由 libvterm 和 QPainter 实现，远程桌面使用 OpenGL 渲染，不依赖 Qt WebEngine 或浏览器内核。项目面向 Linux、Windows 和 macOS。

![ishell 主窗口：左侧是资产列表，右侧是本地终端](<docs/screenshots/main-window.png>)

- [功能概览](#功能概览)
- [从源码构建](#从源码构建)
- [使用指南](#使用指南)
  - [RDP 远程桌面连接](#rdp-远程桌面连接)
- [数据与安全](#数据与安全)
- [开发与测试](#开发与测试)

## 功能概览

| 功能 | 说明 |
| --- | --- |
| 本地终端 | 启动时自动打开本机 shell。Linux 和 macOS 使用 PTY；Windows 使用 `QProcess` 启动命令解释器，不使用 ConPTY。 |
| 串口终端 | 扫描或手动填写设备，配置波特率、数据位、校验位、停止位及流控；支持本地回显和手动重连。 |
| SSH | 支持密码、公私钥及带口令的私钥；终端尺寸同步到远端。连接失败时可查看中文提示和可复制的错误详情。 |
| SFTP / SCP | 在 SSH 页签内打开文件面板，也可单独打开文件管理页签。支持目录浏览、文件上传下载和传输队列。 |
| VNC / RDP | 远程桌面可在页签、独立窗口和全屏之间切换。VNC 使用 LibVNCServer；RDP 使用 FreeRDP 3，连接入口仅在启用 RDP 的 Linux 客户端中显示。 |
| 资产管理 | 将连接分组，搜索、复制和编辑资产，并通过加密文件备份或迁移配置。 |

## 从源码构建

### 基础构建：终端、串口、SSH 和文件管理

需要支持 C++11 的编译器、CMake、Qt 5（可使用 Qt 5.12.12）、OpenSSL 和 libssh2。Qt 需要 Widgets、Concurrent、Sql、Network、SerialPort 模块，运行时还需要 SQLite 驱动。libvterm 源码已随仓库提供，无需单独安装。下面的 `cmake -S … -B …` 命令需要 CMake 3.13 或更新版本。

在 Debian / Ubuntu 上，可先安装基础依赖：

```bash
sudo apt install build-essential cmake ninja-build qtbase5-dev \
  libqt5serialport5-dev libqt5sql5-sqlite libssl-dev libssh2-1-dev
```

在仓库根目录执行：

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DWITH_LIBVNCSERVER=OFF -DWITH_FREERDP=OFF
cmake --build build --parallel
./build/ishell
```

以上启动命令适用于 Linux 和 macOS；Windows 下运行生成的 `ishell.exe`，并确保 Qt 和依赖库的 DLL 可被找到。

- **找不到 Qt 5？** 配置时添加 `-DCMAKE_PREFIX_PATH=/path/to/Qt/5.12.12/gcc_64`，替换为实际安装位置。如果同机安装了 Qt 6，可在新构建目录配置时再用 `-DQT_DIR=/path/to/Qt/5.12.12/gcc_64/lib/cmake/Qt5`，明确选中包含 `Qt5Config.cmake` 的目录。
- **找不到 Libssh2？** 某些发行版的 `libssh2-1-dev` 只提供 pkg-config 文件。ishell 需要可供 `find_package(Libssh2 CONFIG)` 使用的 CMake 配置。可用 [vcpkg](https://github.com/microsoft/vcpkg) 安装 `openssl` 和 `libssh2`，并在新构建目录配置时添加 `-DCMAKE_TOOLCHAIN_FILE=/path/to/vcpkg/scripts/buildsystems/vcpkg.cmake`。

### 启用远程桌面

直接运行 CMake 时，以下两个选项默认均为 **`ON`**。上面的基础构建示例显式关闭了它们，因此不需要安装相应依赖。在已有构建目录中更改开关时，要重新运行 CMake 配置命令。

| 选项 | 额外依赖与说明 |
| --- | --- |
| `-DWITH_LIBVNCSERVER=ON` | 需要提供 `LibVNCServer::vncclient` CMake 目标的 LibVNCServer。 |
| `-DWITH_FREERDP=ON` | 需要 FreeRDP 3、WinPR 和 FreeRDP 客户端库。Linux 链接还需要 `rdpsnd-common` 和 `remdesk-common`；并非所有发行版开发包都提供这两个库。|

启用其中任一功能还需要 Qt OpenGL 模块和系统 OpenGL 开发库。Debian / Ubuntu 上可安装 `libqt5opengl5-dev` 和 `libgl1-mesa-dev`。依赖装在非标准位置时，将安装前缀加到 `CMAKE_PREFIX_PATH`。

### 生成 Debian 安装包

在 Ubuntu 22.04 或兼容的 Debian 系构建环境中，准备好主程序依赖以及 `dpkg-deb`、`patchelf`、`strip`、`gzip`。从仓库根目录运行：

```bash
CMAKE_PREFIX_PATH=/path/to/Qt/5.12.12/gcc_64 bash packaging/build-deb.sh
```

将 Qt 路径替换为实际安装位置。脚本使用 `build-deb/` 构建；新构建目录默认启用 VNC 和 RDP，已有目录沿用 CMake 缓存。要明确启用或关闭 RDP，可在上述命令前加 `WITH_FREERDP=ON` 或 `WITH_FREERDP=OFF`。启用时需准备[远程桌面构建依赖](#启用远程桌面)。安装包描述只列出实际启用的远程桌面协议。

生成的文件位于 `dist/ishell_<version>-<deb-revision>_<arch>.deb`；`DEB_REVISION` 默认是 `2`。可用 `sudo apt install ./dist/实际包名.deb` 安装，然后从应用菜单启动 ishell。软件包附带 Qt 运行库和插件，目标系统仍须满足 glibc 和 OpenGL 等系统依赖。

[打包脚本](<packaging/build-deb.sh>)会用同一套 Qt 编译并随包安装 fcitx 平台输入法插件，以避免与发行版 Qt 的版本不匹配。[插件构建脚本](<packaging/build-fcitx-qt5.sh>)首次需要联网下载 fcitx-qt5 1.2.7（需要 `curl`），源码默认缓存到 `build-deb/_deps/`。编译还需要 Qt 5 私有头文件、Qt DBus、`pkg-config`、`libxkbcommon-dev` 和 `libx11-dev`；用发行版 Qt 时需安装 `qtbase5-private-dev`。使用输入法时，目标系统仍需安装并运行相应的 fcitx 输入法。

## 使用指南

1. **添加资产**：在左侧新建分组，然后点击分组旁的 `+` 添加连接。同一条资产可以保存 SSH、VNC、RDP 和串口参数；SSH、VNC、RDP 共用主机地址，串口填写本地设备。常用端口为 SSH `22`、VNC `5900`、RDP `3389`。
2. **打开连接**：双击资产默认连接 SSH；如果未填主机但配置了串口，则打开串口。在完整资产管理窗口或侧边栏中，右键资产或分组即可弹出快捷操作。通过 **设置 → 资产管理** 可以查看完整列表。
3. **传输文件**：点击 SSH 页签工具栏中的 **文件管理**，或从资产菜单直接打开文件管理页签。选择或拖入文件后，在队列里点击 **开始上传**；下载则从文件右键菜单进入。目录浏览和操作始终依赖远端的 SFTP 子系统，即使传输方式选了 SCP。目前两种方式都不支持递归上传或下载目录。
4. **调整终端**：在 **设置 → 终端设置** 中选择等宽字体、字号、配色和回滚行数。这些设置对已打开的终端即时生效；终端类型（`TERM`）只影响之后建立的 SSH 会话。

![文件管理页签底部的传输队列](<docs/screenshots/transfer-panel.png>)

| 快捷键 | 作用 |
| --- | --- |
| `Ctrl+Shift+T` | 新建本地终端 |
| `Ctrl+Shift+B` | 显示或隐藏资产侧边栏 |
| `Ctrl+Shift+C` / `Ctrl+Shift+V` | 在终端中复制选区 / 粘贴 |
| `Shift+PageUp` / `Shift+PageDown` | 翻看终端回滚历史 |

如果 Linux 提示串口无权限，请检查设备所属组。Debian / Ubuntu 上通常需要加入 `dialout` 组，变更组成员后须重新登录。

### RDP 远程桌面连接

1. **准备远端主机**：在目标主机上启用远程桌面服务，确认登录账号有远程桌面权限，且客户端能访问其 RDP 端口（默认 `3389`）。ishell 不验证 RDP 服务器证书，请通过可信网络或 VPN 连接。
2. **配置资产**：新建或编辑资产，填写主机地址，在 **RDP 认证** 中填写远端用户名和端口。密码可以留空，连接时再按提示输入；这样不会将该密码保存到资产数据库。
3. **发起连接**：保存后，在资产侧边栏或资产管理窗口中右键点击该资产，选择 **RDP**。不要双击：有主机地址时，双击打开的是 SSH。

如果右键菜单中没有 **RDP**，请先确认右键点击的是资产而非分组。该入口仅在 Linux 上且构建时启用了 `WITH_FREERDP` 才会显示；上面的基础构建示例关闭了此选项。需要自行构建时，请按[启用远程桌面](#启用远程桌面)准备依赖，用 `-DWITH_FREERDP=ON` 重新配置并编译。

## 数据与安全

- **本地存储**：资产数据库位于 `~/.ishell/ishell.db`。SSH、VNC、RDP 密码和 SSH 私钥口令以明文存储；应用没有主密码或系统钥匙串集成。请限制目录访问权限并使用磁盘加密。界面隐藏密码不等于加密存储。
- **备份与迁移**：资产侧边栏的 **备份/恢复** 可生成 `ishell_backup.data`。备份使用 AES-256-GCM 和用户设置的密码；可选择是否包含 SSH 密码、私钥口令及密钥文件，VNC 和 RDP 密码始终包含。恢复密钥会写入 `~/.ishell/keys/`。**全量恢复会替换现有资产**，增量恢复则追加导入。旧版加密格式与当前格式不兼容；请在仍能读取旧数据的环境中保留资产并重新备份。
- **远端身份验证**：SSH 和文件管理当前不校验 `known_hosts`，RDP 不验证服务器证书，经典 VNC 流量本身也不加密。请在可信网络中连接已确认的主机；不要直接通过不可信网络使用这些连接。VNC 如需跨网络使用，建议通过 VPN 或由外部 SSH 客户端建立的隧道。

## 开发与测试

终端组件可以单独构建，不需要 SSH 或远程桌面依赖。以下命令在 Linux 上运行终端逻辑自测和 PTY 往返测试：

```bash
cmake -S terminal -B build-terminal -G Ninja
cmake --build build-terminal --parallel
QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --selftest
QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --ptytest
```

Qt 未装在系统默认位置时，同样可用 `CMAKE_PREFIX_PATH` 指定安装路径。更多演示和调试参数见[终端组件文档](<terminal/README.md>)。

修改连接或界面时，建议至少手动验证一次连接、断开和重连；涉及文件管理时，另测上传、下载和取消。欢迎提交 Issue 和 PR，附上系统、Qt 版本、构建选项和复现步骤；界面改动可附截图。

## 许可证

本项目使用 [MIT 许可证](<LICENSE>)。Qt、libssh2、libvterm、OpenSSL、LibVNCServer、FreeRDP 等第三方组件遵循各自的许可证；分发二进制或安装包时也须遵守其条款。
