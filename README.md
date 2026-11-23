# ishell

**一个把本地终端、串口终端、SSH、SFTP/SCP 文件管理、VNC 远控和资产组织放进同一个窗口的跨平台桌面工作台。**

ishell 使用 C++11 + Qt 编写，网络与渲染全部走原生实现：`libssh2` 负责 SSH / SFTP / SCP，
`LibVNCServer`（rfbclient）负责 VNC，`libvterm` + `QPainter` 负责终端，VNC 画面通过 OpenGL 纹理上屏。
项目不依赖 Qt WebEngine / WebSockets，也不需要浏览器内核。

支持 Windows、Linux（Ubuntu、统信 UOS、Deepin 等）和 macOS。

![主窗口：资产侧边栏 + 本地终端页签](docs/screenshots/main-window.png)

## 目录

- [功能一览](#功能一览)
- [界面截图](#界面截图)
- [快速开始](#快速开始)
- [使用指南](#使用指南)
- [配置与数据](#配置与数据)
- [项目结构](#项目结构)
- [架构说明](#架构说明)
- [开发与测试](#开发与测试)
- [已知限制](#已知限制)
- [第三方组件](#第三方组件)
- [许可证](#许可证)
- [参与贡献](#参与贡献)

## 功能一览

| 模块 | 状态 | 说明 |
|---|---|---|
| 本地终端 | 已支持 | 启动即打开 `$SHELL` / `cmd.exe`，Unix 使用真实 PTY |
| 串口终端 | 已支持 | 设备、波特率、数据位、校验位、停止位、流控可配置，原生终端渲染 |
| SSH 会话 | 已支持 | 密码或公私钥认证、pty 尺寸同步、中文状态卡片 |
| 文件管理 | 已支持 | SFTP / SCP 双传输方式，支持独立页签和 SSH 会话内嵌面板 |
| VNC 远控 | 可选（默认关闭） | 启用 `WITH_LIBVNCSERVER` 后提供原生 RFB + OpenGL 渲染，可停靠页签、独立窗口、全屏 |
| 资产管理 | 已支持 | 分组树、搜索、快捷操作栏、右键菜单、复制粘贴、加密备份/恢复 |
| RDP | 可选（默认关闭） | 启用 `WITH_FREERDP` 后在 Linux/X11 构建中使用 FreeRDP + OpenGL 嵌入式 RDP 页签 |
| 界面主题 | 已支持 | 全局浅色科技风主题、统一线性图标 |

### 设计取舍

- **原生渲染**：终端和 VNC 都不再经过 WebView，构建产物更小，也没有浏览器沙箱、输入法和剪贴板兼容问题。
- **单窗口 + 页签**：本地终端、串口、SSH、文件管理、VNC 都是页签；关闭最后一个页签会自动补回本地终端，不会留下空窗口。
- **资产常驻侧边栏**：主窗口左侧固定资产树，随时双击打开连接；需要完整列视图时再用独立资产管理窗口。
- **状态可解释**：连接中、失败、断开都显示中文状态卡片，给出原因、排查建议和可复制的技术详情，而不是把原始错误直接刷进终端。
- **线程边界清晰**：libssh2 / libvncclient / libfreerdp 只在各自工作线程中使用，GUI 线程只负责界面与渲染。

## 界面截图

**资产管理**：分组树、搜索、选中后的快捷操作栏与完整列视图。

![资产管理窗口](docs/screenshots/asset-manager.png)

**资产编辑密码**：密码、私钥口令、VNC/RDP 密码默认隐藏，右侧眼睛图标可临时切换明文。

![资产编辑密码](docs/screenshots/asset-edit-password.png)

**终端设置**：终端类型、等宽字体、配色与回滚行数均可即时调整。

![终端设置](docs/screenshots/terminal-settings.png)

**原生终端组件**：16 / 256 / 真彩色、粗斜体、CJK 对齐等能力演示。

![原生终端](docs/screenshots/terminal-demo.png)

**统一弹窗**：消息、警告、错误和确认框共用一套圆角卡片、状态图标和主题按钮。
圆角通过透明窗口实现，依赖桌面合成器；X11 下需要启用合成器（现代桌面默认启用），
否则圆角外可能露出黑边。

![统一弹窗](docs/screenshots/message-dialog.png)

## 快速开始

### 环境要求

- CMake ≥ 3.5（建议 3.16+）与支持 C++11 的编译器
- Qt 5.12+（Widgets、Concurrent、Sql、Network、SerialPort；启用 VNC 时还需要 OpenGL）。
  当前代码按 Qt5 API 编写；CMake 的 `find_package(QT NAMES Qt6 Qt5 ...)` 会优先探测 Qt6，
  如果系统同时装了 Qt6，请显式把 `CMAKE_PREFIX_PATH` 指向 Qt5。
- OpenSSL
- libssh2
- LibVNCServer（可选，启用 VNC 时需要，提供 `rfbclient` 与 CMake config）
- FreeRDP 3 + WinPR（可选，启用 RDP 时需要，仅支持 Linux/X11）
- Linux 额外需要 pthread、rt 和 `libutil`（`forkpty`）；启用 VNC 时还需要 GL。
  Qt 的 xcb 平台插件运行时仍会使用系统 X11/Wayland 库，但项目不再直接链接 Xlib。
- Windows 额外链接 `ws2_32`
- `libvterm 0.3.3` 已裁剪后放在 `terminal/libvterm/`，无需单独安装

> 当前开发环境：Linux + Qt 5.12.12 + g++-11 + vcpkg 提供的 OpenSSL / libssh2 + 源码安装的 LibVNCServer。

### 依赖安装

OpenSSL 和 libssh2 可以用 vcpkg 安装（Windows / macOS / Linux 通用）：

```bash
git clone https://github.com/microsoft/vcpkg
./vcpkg/bootstrap-vcpkg.sh          # Windows 下为 bootstrap-vcpkg.bat

./vcpkg/vcpkg install openssl libssh2
```

Qt 请通过 Qt 官方安装器或系统包管理器安装。Debian / Ubuntu 可以使用：

```bash
sudo apt install build-essential cmake ninja-build \
  qtbase5-dev qttools5-dev-tools libqt5serialport5-dev \
  libssl-dev libssh2-1-dev \
  libx11-dev libxext-dev libxcursor-dev libgl1-mesa-dev
```

CMakeLists 通过 `find_package(Libssh2 CONFIG REQUIRED)` 查找 libssh2 的 CMake config；
如果系统包只提供 pkg-config 而没有 `libssh2-config.cmake`，请改用 vcpkg 或从源码安装 libssh2。

启用 VNC（`-DWITH_LIBVNCSERVER=ON`）时，LibVNCServer 需要提供 `rfbclient` 和
`LibVNCServerConfig.cmake`。如果所用的 vcpkg 基线或发行版包没有合适的 CMake config，
直接从源码安装即可（默认装到 `/usr/local`）：

```bash
git clone https://github.com/LibVNC/libvncserver.git
cmake -S libvncserver -B libvncserver/build -DCMAKE_BUILD_TYPE=Release
cmake --build libvncserver/build -j
sudo cmake --install libvncserver/build
```

构建配置阶段如果 `find_package(LibVNCServer CONFIG REQUIRED)` 报错，请确认
`LibVNCServerConfig.cmake` 在 `CMAKE_PREFIX_PATH`（或 `/usr/local`）能被找到。

### 调整 CMake 的依赖路径

`CMakeLists.txt` 不再写死 vcpkg 工具链路径。需要 vcpkg 时通过命令行传入：

```bash
cmake -S . -B build \
  -DCMAKE_TOOLCHAIN_FILE=/path/to/vcpkg/scripts/buildsystems/vcpkg.cmake
```

使用系统包时不需要工具链文件，通过 `-DCMAKE_PREFIX_PATH=/path/to/Qt/5.12.12/gcc_64`
指定 Qt 等依赖的位置即可。

### 可选协议开关

LibVNCServer 和 FreeRDP 都是可选的，默认关闭。不打开时对应的源码不会参与编译，
CMake 也不会去查找这两个库，VNC / RDP 入口在界面上会显示为不可用。

| CMake 选项 | 默认值 | 说明 |
|---|---|---|
| `WITH_LIBVNCSERVER` | `OFF` | 启用 LibVNCServer（VNC）支持 |
| `WITH_FREERDP` | `OFF` | 启用 FreeRDP（RDP）支持，仅限 Linux/X11 |

```bash
# 只启用 VNC
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DWITH_LIBVNCSERVER=ON

# 同时启用 VNC 和 RDP
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DWITH_LIBVNCSERVER=ON \
  -DWITH_FREERDP=ON
```

已有的 `build` 目录会缓存选项值，切换开关后重新执行一次 `cmake -S . -B build`
（或删除 `CMakeCache.txt`）即可生效。

### 构建主程序

```bash
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/5.12.12/gcc_64

cmake --build build -j
./build/ishell
```

构建产物：

- `build/ishell` —— 主程序
- `build/terminal/term-demo` —— 终端组件的 demo / 自测程序

不指定 `-DISHELL_VERSION` 时，CMake 会把当前 git 提交的短哈希作为版本号
（例如 `11a1086`），About 对话框会直接显示它；发布打包脚本则显式使用
`appversion.h` 中的版本号。

### 只构建终端组件

`terminal/` 可以脱离 libssh2、LibVNCServer 单独构建，适合修改终端渲染时快速验证
（独立构建固定使用 Qt5，见 `terminal/CMakeLists.txt`）：

```bash
cmake -S terminal -B build-terminal -G Ninja \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/5.12.12/gcc_64
cmake --build build-terminal

QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --selftest
QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --ptytest
```

其他 demo 参数（`--screenshot`、`--preedit`、`--settings`、`--bench`、`--shell`、`--script` 等）
见 [terminal/README.md](terminal/README.md)。

> 仓库中的 `ishell.pro` 是早期 qmake 工程，未同步终端组件、主题、VNC 独立窗口等新文件。
> 当前以 CMake 构建为准。

### 生成 .deb

在 Ubuntu 22.04 / Debian 系发行版上执行：

```bash
./packaging/build-deb.sh
```

Qt 不在系统默认搜索路径时，用 `CMAKE_PREFIX_PATH` 指定：

```bash
CMAKE_PREFIX_PATH=/path/to/Qt/5.12.12/gcc_64 ./packaging/build-deb.sh
```

脚本会以 Release 模式构建、剥离调试符号，并把主程序、桌面入口、hicolor 图标和
Debian 元数据打包到 `dist/ishell_<version>-1_<arch>.deb`。

安装包是自包含的：脚本会把 Qt 运行库、Qt 插件（xcb / offscreen 平台、OpenGL 集成、
SQLite 驱动、图片格式、输入法）、ICU、X11/xcb、字体、SQLite 和 `libvncclient` 等
依赖全部复制到 `/usr/lib/ishell/lib` 与 `/usr/lib/ishell/plugins`。二进制通过
`$ORIGIN/lib` 和 `qt.conf` 定位随包库与插件，解包到任意目录也能运行；运行时只依赖
目标系统的 glibc、`libstdc++6` / `libgcc-s1` 和显卡驱动栈（`libgl1` / `libegl1`），
不再需要安装 Qt 或 `libvncclient1`。因此 .deb 会比只装二进制时大（当前约 25 MB）。

## 使用指南

### 主窗口与页签

- 启动后默认打开本机终端：
  - Linux / macOS 读取 `$SHELL`，不可用时依次回退到登录 shell、`/bin/bash`、`/bin/sh`
  - Windows 读取 `COMSPEC`，回退到 `cmd.exe`
- 左侧是资产侧边栏；页签栏左上角（紧贴侧边栏边界）有常驻的显示/隐藏按钮，也可以用 `视图 → 资产侧边栏`
  或 `Ctrl+Shift+B`。显隐状态与宽度会保存到 `QSettings`。
- `设置 → 新建本地终端`（`Ctrl+Shift+T`）随时开一个新的本地终端页签。
- 关闭最后一个页签后会自动打开默认本地终端。
- 页签上的关闭按钮作用于对应会话；关闭页签会结束该连接。

### 资产管理

资产保存在本地 SQLite 数据库中，可以按分组组织。

- 侧边栏顶部提供 **新建组 / 备份恢复 / 刷新 / 隐藏** 快捷按钮，搜索框按名称、用户名、主机、SSH 端口和串口设备过滤。
- **选中资产**后，树上方会出现快捷操作栏：`SSH`、`VNC`、`RDP`（Linux 构建）、`文件管理`、
  `编辑`、`删除`、`复制` 都可以直接操作；串口、分组的 `新增连接`、刷新/粘贴等其余操作
  收在 `更多` 菜单里，左键点击即可，不再必须先右键。侧边栏操作栏会随宽度自动换行，
  独立资产管理窗口保持单行。
- **双击资源**默认打开 SSH；如果主机留空且配置了串口，则直接打开串口。**右键资源**仍可以：
  - `SSH连接` / `串口连接` / `VNC连接`
  - `RDP连接`（仅 Linux 菜单可见，默认构建下未启用）
  - `文件管理`（独立的 SFTP 文件管理页签）
  - `编辑`、`删除`、`复制`
- **右键分组**可以新增连接、刷新、重命名、删除分组（连同分组内资源）；
  如果之前复制过资源，还可以把资源 `粘贴` 到该分组。
- **每个分组右侧的 `+` 按钮**可以直接在该分组下新增连接，和右键分组 → `新增连接` 等价。
- `设置 → 资产管理...` 打开独立窗口，提供带用户名、Host、SSH/VNC/RDP 端口和串口的完整列视图，适合批量整理。
- 编辑连接时通过顶部的 **SSH 认证 / VNC 认证 / RDP 认证 / 串口** 页签选择要配置的协议，
  再填写对应参数。编辑窗口使用统一的 `AppDialog` 卡片样式（自绘标题栏、圆角、关闭按钮），
  新建对话框可以直接继承 `AppDialog` 复用这套样式：
  - 名称放在页签上方，所有协议公用；主机放在页签下方，仅 SSH / VNC / RDP 需要填写，串口页签下隐藏
  - SSH 认证：端口（默认 22）、密码，或公钥/私钥文件 + 私钥口令
  - VNC 认证：端口（默认 5900）、密码可留空（用户名会保存，但当前认证只使用密码）
  - RDP 认证：端口（默认 3389）、用户名、密码
  - 串口：设备（可自动扫描或手动输入）、波特率、数据位、校验位、停止位、流控
  - 密码、私钥口令、VNC/RDP 密码默认显示为圆点；输入框右侧的眼睛图标可临时切换明文，
    再次点击恢复隐藏

> 同一条资产可以同时保存 SSH、VNC、RDP 和串口参数，互不影响；右键菜单按已配置的内容显示对应入口。

![侧边栏：分组右侧的 + 按钮与快捷操作栏](docs/screenshots/sidebar-group-actions.png)

#### 备份与恢复

`备份/恢复` 对话框支持三种操作：

| 操作 | 行为 |
|---|---|
| 备份 | 导出全部资产（含密码、私钥口令和密钥文件内容）到指定目录下的 `ishell_backup.data`，需要设置密码 |
| 全量恢复 | 清空当前资产后导入备份 |
| 增量恢复 | 按分组追加导入，不删除现有资产 |

备份文件是 AES-256-GCM 加密后的 JSON（PBKDF2-HMAC-SHA256 派生密钥，每次随机 salt/IV）。
备份对话框提供 **SSH 密码**、**私钥口令**、**密钥文件** 三个选项，默认全部勾选；
未勾选的内容不会写入备份，恢复后需要手动补填或提供对应文件。VNC / RDP 密码始终包含在备份中。
勾选密钥文件时，恢复会把它写入 `~/.ishell/keys/`（Unix 下目录 0700、私钥 0600、公钥 0644）
并更新连接路径；无法读取的密钥文件会跳过，并在备份完成后提示。

**默认全选时，备份文件等同于全部凭据。请使用强密码，并妥善保管备份文件。**

### SSH 会话

- 认证方式：
  - 密码：`libssh2_userauth_password`
  - 公私钥：`libssh2_userauth_publickey_fromfile`，支持带口令的私钥
- 新建会话时把 `设置 → 终端设置` 中的终端类型作为 `TERM` 发送给远端；修改后只对**新建会话**生效。
- 终端尺寸变化会排队交给 SSH 会话线程，在 pty 请求或 `libssh2_channel_request_pty_size()` 中应用；
  即使窗口在连接建立前就改变大小，尺寸也不会丢失。
- 连接中 / 失败 / 断开时，终端上方显示中文状态卡片：
  - 失败时给出原因（握手超时、算法不兼容、端口不是 SSH、认证失败等）和排查建议
  - 技术详情放在可复制的详情框中，不污染终端输出
  - 提供 `重试` 和 `关闭标签页`
- 页签工具栏右侧显示 `用户名@主机:端口`，左侧是 **文件管理** 开关。

### 串口会话

- 在资产编辑对话框顶部选择 **串口** 页签后配置，所有参数随资产保存在 SQLite 中，也包含在加密备份里：
  - 串口设备：自动扫描当前可用设备，也可以手动输入，例如 `/dev/ttyUSB0`、`/dev/ttyACM0`、`COM3`
  - 波特率：常用值下拉，可直接输入自定义值（默认 `115200`）
  - 数据位：5 / 6 / 7 / 8（默认 8）
  - 校验位：无 / 奇 / 偶 / 标记 / 空格（默认无）
  - 停止位：1 / 1.5 / 2（默认 1）
  - 流控：无 / 硬件 RTS/CTS / 软件 XON/XOFF（默认无）
- 打开串口成功后终端直接收发原始字节，没有 SSH 那样的登录过程；`重连` 会关闭并重新打开设备。
- 设备本身不回显输入时，可打开工具栏的 **本地回显**，把键入内容显示在终端上（每个会话单独设置）。
- 打开失败、设备被拔出或权限变化时显示中文状态卡片，给出原因和排查建议：
  - Linux 无权限：把当前用户加入 `dialout` 组（`sudo usermod -aG dialout $USER`）后重新登录
  - 设备被占用：先关闭串口助手、ModemManager 等占用程序
  - 设备名不存在：确认 USB 转串口已插好，设备名与 `ls /dev/ttyUSB* /dev/ttyACM*` 一致
- 串口终端同样使用全局终端设置（字体、配色、回滚行数）。

### 文件管理

文件管理有两种形态，底层复用同一套 `FolderItemWidget` + `SFTPClient`：

1. **SSH 会话内嵌面板**：SSH 页签工具栏 → `文件管理`，终端右侧展开/收起。
   使用同一份连接配置建立独立的 SFTP 会话，失败时只在面板内显示状态卡片，可以重试或收起。
2. **独立文件管理页签**：右键资产 → `文件管理`，适合需要完整空间和目录树的场景。

主要操作：

- 地址栏输入路径后回车或点 `跳转`；`返回上一级`；双击目录进入。
- 目录浏览、新建、重命名、删除始终使用 SFTP（远端需要启用 SFTP 子系统）。
- 上传/下载的传输方式可在工具栏选择 **SFTP** 或 **SCP**：
  - SFTP：`libssh2_sftp_*`，支持大文件、进度显示、失败清理
  - SCP：`libssh2_scp_send64` / `libssh2_scp_recv2`，调用远端 `scp`，**只支持单个文件**
  - 选择结果保存在 `QSettings` 的 `fileManager/transferProtocol`，下次打开沿用
- 上传：选择多个文件后，文件列表底部会滑出传输面板，任务默认停在“等待中”，
  点 `开始上传` 后逐个执行；也可以把文件从桌面拖进文件列表。
- 下载：右键文件 → `下载`，选择本地目录；同名文件会先确认是否覆盖。
- 新建文件夹、重命名、删除；删除目录会递归删除，符号链接只删除链接本身。
- 文件列表显示大小、链接数、类型、权限、用户/用户组和修改时间；符号链接在类型列单独标注，不展开成目标类型。
- 键盘：`F5` 刷新、`F2` 重命名、`Delete` 删除。
- 传输面板嵌在文件列表底部，显示总进度、实时速率和每个任务的状态，支持 `取消`、`清空`；
  工具栏的 `传输队列` 按钮或面板标题栏的收起按钮可以随时隐藏/显示，新任务入队时会自动滑出。
  取消只终止当前传输，SFTP 会话仍然可用，半成品文件会按失败流程清理。
- 连接断开时显示状态卡片；重连后会回到断开前所在目录。

> 当前只支持上传/下载**文件**：上传目录会被跳过并提示，目录不会递归上传，也不能直接下载目录。

![文件管理：传输队列从底部滑出](docs/screenshots/transfer-panel.png)

### VNC 远控

- 默认使用 `5900` 端口，认证方式为经典 VNC 密码认证（`vncUserName` 不参与认证）。
  密码可以留空，用于未启用认证的 VNC 服务器；如果服务器要求密码，连接状态卡片会提示
  检查密码配置。
- `VncViewerWidget` 是原生 OpenGL 控件：远端画面只上传发生变化的区域，避免整帧重绘。
- 页签工具栏提供：
  - **重新连接**：断开当前 RFB 会话并用当前参数重新握手，无需关闭页签
  - **独立窗口**：把当前 VNC 会话弹出为独立窗口，连接继续复用，不会重新握手
  - **全屏**：把会话放入独立窗口并全屏；全屏时保留顶部工具栏，用于退出全屏或停靠
  - **Ctrl+Alt+Del**：连接成功后可用，向远端依次发送 Control、Alt、Delete 键
- 连接中、连接失败和会话意外断开都会在画面上显示状态卡片，失败时给出排查建议
  和可复制的错误信息；卡片上的 `重试` / `重新连接` 与工具栏按钮等价。
- 独立窗口内可以点 **停靠标签页** 回到主窗口；关闭独立窗口即结束该 VNC 会话。
- 独立窗口也响应窗口管理器自带的全屏/还原，工具栏文字会同步变化。
- `Tab` / `Shift+Tab` 发送给远程桌面，不参与 Qt 焦点链切换。
- 远端剪贴板文本会同步到本地剪贴板（单向；本地剪贴板暂不会发往远端）。

### 终端设置

`设置 → 终端设置` 打开设置对话框：

| 项目 | 范围 / 默认值 | 生效方式 |
|---|---|---|
| 终端类型 | XTerm 256 色（默认）、XTerm、Screen 256 色、Screen、VT220、VT100、ANSI | 写入下次 SSH pty 请求，只影响新会话 |
| 字体 | 只列出等宽字体，包含常见等宽中文字体 | 即时应用到所有已打开终端 |
| 字号 | 6–48 pt，默认 11 pt | 即时应用到所有已打开终端 |
| 文字颜色 | 默认 `#D0D0D0` | 即时应用到所有已打开终端 |
| 背景色 | 默认 `#101418` | 即时应用到所有已打开终端 |
| 回滚行数 | 0–100000，默认 2000（0 表示不保留历史） | 即时应用到所有已打开终端 |

设置保存在 `QSettings` 的 `terminal/*` 键下。预览区会实时显示字体、配色和单元格尺寸。

### 终端快捷键

| 快捷键 | 作用 |
|---|---|
| `Ctrl+Shift+C` | 复制选区 |
| `Ctrl+Shift+V` | 粘贴 |
| `Ctrl+Shift+A` | 全选 |
| `Shift+PageUp` / `Shift+PageDown` | 向上/向下翻回滚区 |
| `Ctrl+Shift+Home` / `Ctrl+Shift+End` | 跳到历史顶部 / 回到底部 |
| `Shift+左键` | 应用开启鼠标上报时强制选择文本 |
| `Shift+滚轮` | 应用开启鼠标上报时翻回滚区 |
| `Tab` / `Shift+Tab` | 发送给远端 shell（命令补全 / 反向补全），不切换 Qt 焦点 |

终端组件还支持 IME 预编辑、中文双列宽、括号粘贴、鼠标上报、备用屏幕、焦点上报、
标题（OSC 0/2）和 OSC 52 写剪贴板。

### 全局快捷键

| 快捷键 | 作用 |
|---|---|
| `Ctrl+Shift+B` | 显示 / 隐藏资产侧边栏 |
| `Ctrl+Shift+T` | 新建本地终端 |

### RDP（可选）

RDP 使用 FreeRDP 3 直接嵌入主窗口标签页，不再启动外部 X11 窗口。页签内提供：

- OpenGL 纹理渲染，自适应等比缩放的远程桌面画面
- 鼠标移动 / 按键 / 滚轮，键盘按下与释放成对发送
- `Ctrl+Alt+Del` 快捷按钮
- `重新连接` 与 1024×768 ~ 1920×1080 的分辨率切换
- 与 VNC 一致的独立窗口、全屏和重新停靠
- 连接中 / 失败 / 断开的统一状态卡片，失败后可重试

如果资产里没有保存 RDP 密码，打开连接时会弹出一次登录密码输入框；输入的密码
只用于当前会话，不会写回资产数据库。留空则会用空密码继续连接。

需要 RDP 时安装 FreeRDP 3 + WinPR，并在配置时打开开关：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DWITH_FREERDP=ON
```

该开关目前只支持带 X11 的 Linux/Unix 构建；未启用时界面的 `RDP` 入口为不可用状态。

> FreeRDP 的静态库如果带 LTO，需要与当前编译器的主版本兼容。若使用 vcpkg
> 预编译包时出现 `bytecode stream ... generated with GCC compiler older than 10.0`
> 之类的错误，请用同一编译器重新构建 FreeRDP，或换用兼容的 GCC 版本。
>
> vcpkg 默认以 `-flto` 构建 FreeRDP。如果 `/usr/bin/ld` 指向 gold，链接 ishell
> 时可能出现 `__cpu_model` 未定义；这是 gold 处理带 LTO 静态库时的链接顺序问题，
> 与 GCC 版本无关。CMake 在 GNU/Linux 且启用 `WITH_FREERDP` 时会自动为 ishell
> 追加 `-fuse-ld=bfd`，不需要手动传 `CMAKE_EXE_LINKER_FLAGS`。也可以关闭
> FreeRDP 的 LTO 后重新构建 vcpkg 包，这样连 bfd 也不需要指定。

## 配置与数据

### 数据位置

| 内容 | 位置 |
|---|---|
| 资产数据库 | `~/.ishell/ishell.db`（SQLite，首次启动自动创建） |
| 恢复的密钥文件 | `~/.ishell/keys/<uuid>/`（Unix 下私钥 0600，目录 0700） |
| 备份文件 | 用户选择目录下的 `ishell_backup.data` |
| 应用设置（QSettings） | Linux：`~/.config/ishell/ishell.conf`；Windows：注册表；macOS：plist |

### 常用 `QSettings` 键

| 键 | 含义 |
|---|---|
| `ui/assetSidebarVisible` | 资产侧边栏是否显示 |
| `ui/assetSidebarWidth` | 资产侧边栏宽度 |
| `fileManager/transferProtocol` | `sftp` 或 `scp` |
| `terminal/termType` | 发送给远端的 `TERM` 值 |
| `terminal/fontFamily` / `terminal/fontSize` | 终端字体与字号 |
| `terminal/foregroundColor` / `terminal/backgroundColor` | 终端配色 |
| `terminal/scrollbackLines` | 回滚行数 |

### 安全说明

- 资产数据库中的 SSH / VNC / RDP 密码目前以明文保存在 SQLite 里，应用没有主密码或系统钥匙串集成。
  请依赖磁盘加密和文件权限保护 `~/.ishell/ishell.db`。
- 备份文件包含哪些凭据取决于备份选项；默认全选时包含 SSH 密码、私钥口令和私钥内容，
  拿到备份文件和密码等同于拿到全部凭据。请使用强密码，并限制备份文件的访问权限。
- SSH 连接尚未做 `known_hosts` 主机指纹校验（代码只初始化了 `LIBSSH2_KNOWNHOSTS` 后释放）。
  首次连接陌生主机时请自行确认目标地址，或通过跳板机/VPN 降低风险。
- VNC 使用经典密码认证，RFB 流量本身不加密；跨公网时建议走 SSH 隧道或 VPN。
- RDP 客户端当前自动接受服务器证书（包括自签名或已变更的证书），不会弹出证书确认；
  跨公网使用时请自行确认目标主机，或通过 VPN / 堡垒机降低中间人风险。
- 备份文件使用 AES-256-GCM（PBKDF2-HMAC-SHA256、随机 salt/IV，OpenSSL EVP 实现）认证加密，密码错误或文件被篡改时解密会失败。
- 除 SCP 传输会在远端启动 `scp` 进程外，应用不会自行执行额外命令。

## 项目结构

```text
.
├── main.cpp / mainwindow.*          # 程序入口、主窗口、页签与侧边栏接线
├── apptheme.* / theme.qss / icons/  # 全局主题、样式表和图标资源
├── terminal/                        # 原生终端组件（libvterm + QPainter）
│   ├── libvterm/                    # 上游 0.3.3 裁剪版
│   ├── termwidget.*                 # 输入 / 渲染 / 字形缓存 / IME / 选择 / 回滚
│   ├── terminalsettings.*           # 终端类型、字体、配色、回滚设置
│   ├── ptyprocess.*                 # Unix forkpty + QSocketNotifier
│   └── demo/                        # term-demo：演示、截图、自测、基准
├── localconsole.*                   # 本机命令行页签
├── serialconsole.*                  # 串口会话页签（QSerialPort + TerminalWidget）
├── nativeconsole.*                  # SSH 会话页签（SSHClient + TerminalWidget）
├── sshclient.*                      # libssh2 SSH 会话线程
├── sftpclient.*                     # SFTP / SCP 工作线程
├── sftpdialog.*                     # 独立文件管理页签
├── sshfilepanel.*                   # SSH 页签内的文件管理面板
├── components/
│   ├── appdialog.*                  # 统一风格的无边框对话框基类（标题栏/内容/底部按钮）
│   ├── folderitemwidget.*           # 文件列表、传输队列、目录操作
│   ├── transferpanel.*              # 文件管理底部的传输队列面板（滑出/收起）
│   ├── messagedialog.*              # 统一风格的消息/确认弹窗（替代 QMessageBox）
│   ├── connectionstatusoverlay.*    # 连接状态卡片
│   └── alertwindow.* / confirmdialog.*  # 旧提示窗口 / 输入对话框
├── vncclient.*                      # RFB 会话线程
├── vncviewerwidget.*                # OpenGL 画面渲染与输入
├── vncconsole.*                     # VNC 页签 / 独立窗口内容
├── rdpclient.*                      # FreeRDP 会话线程、帧缓冲与输入队列
├── rdpviewerwidget.*                # RDP 画面缩放渲染与键鼠映射
├── rdpconsole.*                     # RDP 页签工具栏、分辨率与状态卡片
├── connectmanagerui.*               # 侧边栏与资产管理界面
├── connecteditui.*                  # 资源编辑对话框
├── backupandrecoverydialog.*        # 备份 / 恢复
├── db/                              # SQLite 连接、DAO
├── utils/aes.*                      # 备份文件加密
├── packaging/                       # .deb 打包脚本与桌面入口
└── docs/screenshots/                # README 截图
```

## 架构说明

### 线程模型

| 对象 | 所在线程 | 说明 |
|---|---|---|
| `SSHClient` | 独立 `QThread` | 阻塞式 libssh2 调用都在会话线程；GUI 只投递写入和 pty 尺寸请求 |
| `SFTPClient` | 独立 `QThread` | 目录读取、上传、下载异步执行；`mkdir/rmdir/remove/rename` 从 GUI 调用时通过 `BlockingQueuedConnection` 切到工作线程 |
| `VncClient` | 独立 `QThread` | RFB 协议循环；输入事件排队，帧缓冲由互斥锁保护，按脏区域发信号 |
| `RdpClient` | 独立 `QThread` | FreeRDP 连接与事件循环；GDI 帧缓冲由互斥锁保护，输入事件排队执行 |
| `TerminalWidget` | GUI 线程 | libvterm 解析 + QPainter 脏区域重绘 + 字形缓存 |
| `PtyProcess` | GUI 线程 + `QSocketNotifier` | 本地 shell 的 PTY 读写，不阻塞事件循环 |

关键约束：

- GUI 线程不会在后台线程还在使用 libssh2 会话时直接操作同一个会话。
- 终端尺寸变化和写入请求都先入队，由 SSH 会话线程统一应用，连接建立前的请求不会丢。
- VNC 只有发生变化的矩形区域会更新纹理，空闲时轮询间隔为 20ms。
- 终端按脏行/脏区域重绘并合并帧，避免逐字节重绘。

### 渲染

- 终端：libvterm 维护屏幕模型；`QPainter` 绘制单元格，字形按
  `(字形, 前向色, 粗细, 列宽, DPR)` 缓存到 `QPixmap`。CJK 优先使用带中文字形的等宽字体，
  否则按双列宽自动缩放绘制。
- VNC：远端帧写入单张 OpenGL 纹理，只 patch 服务器报告的变化区域；输入坐标从控件映射到远端分辨率。
- RDP：FreeRDP 的 GDI 帧缓冲按脏矩形上传到单张 OpenGL 纹理，只更新服务器报告的变化区域；鼠标坐标反向映射到远端桌面。

## 开发与测试

### 终端组件自测

```bash
# 键盘 / IME / UTF-8 / resize / 回滚 / 滚动条断言
QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --selftest

# forkpty 往返
QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --ptytest

# 渲染基准（211×43 网格，约 9000 个单元格）
./build-terminal/term-demo --bench 120 --geometry 1600x1000

# 离屏截图 / 模拟中文输入法预编辑
QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --screenshot out.png
./build-terminal/term-demo --preedit "nihao 你好"
```

### 主程序手工验收建议

1. 启动后应有本地终端；`Ctrl+Shift+T` 能开新终端；关掉最后一个页签后应自动补回本地终端。
2. 新建分组和资源，检查搜索、重命名、复制/粘贴、删除和备份/恢复。
3. 用密码和公私钥各连一次 SSH，检查状态卡片、窗口缩放后的 pty 尺寸和断线提示。
4. 新建一个串口资产，检查串口设备扫描/手动输入、各通信参数保存后重新打开仍保留；
   用 USB 转串口或 `socat -d -d pty,raw,echo=0 pty,raw,echo=0` 创建虚拟串口，
   验证收发数据、中文显示、本地回显、重连以及拔掉设备后的状态卡片。
5. 在 SSH 页签打开文件管理，上传/下载文件，切换 SFTP/SCP，检查传输面板的滑出/收起、进度、
   取消和重连后的路径。
6. 打开 VNC，测试页签 → 独立窗口 → 全屏 → 停靠，确认连接不会重新握手，键盘和剪贴板正常；
   点 `重新连接` 后应重新握手并恢复画面，手动断开远端 VNC 服务后应出现断开状态卡片，
   并可点击卡片上的 `重新连接` 恢复会话。

主程序目前没有自动化 UI 测试；提交涉及界面的改动时，请附上截图或录屏。

## 已知限制

- RDP 默认未编译启用。
- SSH 未校验 `known_hosts` 主机指纹。
- 资产密码明文保存在 SQLite；没有主密码/钥匙串。
- 备份格式已升级为 AES-256-GCM，旧版本写出的 `ishell_backup.data` 不再兼容；升级后请重新生成备份。
- VNC 按经典密码方式配置，界面没有 TLS/VeNCrypt 选项；本地剪贴板不会发往远端；没有自动重连
  （需要手动点工具栏的 `重新连接`）。
- SCP 只支持单文件；目录不能递归上传/下载；传输中会禁用部分目录操作。
- 串口暂不支持 XMODEM / YMODEM / ZMODEM 等文件传输协议、自动重连和断线自动重开；
  设备重新插好后可点页签工具栏的 `重连`。串口没有 pty 尺寸，远端不会随窗口变化调整行列。
- Windows 本地终端使用 `QProcess` 而不是 ConPTY，窗口尺寸变化不会传给 `cmd.exe`。
- 终端暂不支持搜索、超链接（OSC 8）、sixel/kitty 图形协议；选区拖到边缘不会自动滚动。
- 应用没有加载 Qt 翻译，部分标准按钮（如 `OK` / `Cancel`）会显示英文。
- 页签和窗口状态不会跨进程恢复，重启后需要重新打开连接。

后续可以优先做：`known_hosts` 校验、系统钥匙串/凭据加密、RDP 接入、VNC 双向剪贴板与
TLS、目录递归传输、终端搜索与会话恢复。

## 第三方组件

| 组件 | 用途 | 许可证 |
|---|---|---|
| [Qt](https://www.qt.io/) | 窗口、控件、网络、SQL、OpenGL | LGPLv3 / GPL / 商业许可 |
| [libssh2](https://www.libssh2.org/) | SSH / SFTP / SCP | BSD-3-Clause |
| [LibVNCServer](https://github.com/LibVNC/libvncserver) | VNC 客户端（rfbclient） | GPLv2 |
| [OpenSSL](https://www.openssl.org/) | TLS / AES | Apache-2.0（OpenSSL 3.x） |
| [libvterm](https://www.leonerd.org.uk/code/libvterm/) | VT 解析与屏幕模型 | MIT |

使用和分发时请遵守各组件的许可证；LibVNCServer 的 GPL 条款对闭源分发有影响，需要自行评估。

## 许可证

本项目采用 [MIT License](LICENSE) 开源，Copyright (c) 2026 yangzhao_java。

你可以自由使用、修改和分发本项目的代码，包括用于商业目的，但需要在副本或重要部分中保留
版权声明和许可证声明。软件按“原样”提供，不附带任何明示或暗示的担保。

第三方组件仍遵循各自的许可证，分发时请同时遵守[第三方组件](#第三方组件)中的条款。

## 参与贡献

欢迎提交 Issue 和 PR。提交前建议：

- 先跑一遍 `term-demo --selftest` / `--ptytest`（涉及终端时）。
- 主程序至少完成一次手工验收，并在 PR 中说明测试环境（系统、Qt 版本、依赖来源）。
- 界面改动附截图；保持现有代码风格（两空格缩进、中文界面文案、注释说明“为什么”）。
- 一个 PR 尽量只做一件事，方便审查和回滚。
