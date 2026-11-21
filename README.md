# ishell

<h3>ishell是一个跨平台"Unix/Linux命令行、VNC、RDP、文件管理"工具，可以运行在Windows 、Linux（Ubuntu、统信UOS、Deepin）、 Mac 平台。</h3>

## GUI

  ![FILE MANAGER GUI](https://raw.githubusercontent.com/yz-java/ishell/dev/edit.png)

  ![FILE MANAGER GUI](https://raw.githubusercontent.com/yz-java/ishell/dev/gui-filemanager.png)

  ![mac GUI](https://raw.githubusercontent.com/yz-java/ishell/dev/gui-mac.png)

  ![ubuntu GUI](https://raw.githubusercontent.com/yz-java/ishell/dev/gui-ubuntu.png)

  ![GUI](https://raw.githubusercontent.com/yz-java/ishell/dev/gui.png)

## 默认终端与资产管理

- 主窗口启动后默认打开本机命令行：
  - Linux / macOS：读取 `$SHELL`，找不到时回退到 `/bin/bash` 或 `/bin/sh`
  - Windows：读取 `COMSPEC`（`cmd.exe`）
  - 本地终端使用 PTY（Unix `forkpty`），支持窗口大小变化、回滚和终端设置
- 主窗口左侧常驻**资产侧边栏**：分组树、搜索、双击打开、右键管理，顶部提供新建组/备份恢复/刷新快捷按钮
  - 侧边栏右上角「隐藏侧边栏」按钮；页签栏右上角另有常驻开关，隐藏后可直接点击展开
  - 也可用 `视图 → 资产侧边栏`（`Ctrl+Shift+B`）；显隐和宽度会保存到 `QSettings`
- 资产管理不再占用主窗口 Tab，**设置 → 资产管理...** 仍保留独立弹窗，用于带完整列视图的批量管理
- 关闭最后一个页签后会重新打开默认本地终端，不会留下空窗口

## 界面风格

- 全局浅色科技简洁主题：白色卡片、`#2563eb` 蓝色强调、slate 灰文字、8–10px 圆角和细边框
- 主题样式集中在 [theme.qss](theme.qss)，由 [apptheme.cpp](apptheme.cpp) 统一应用（Fusion 风格、界面字体、调色板和 QSS）
- 菜单、页签、按钮、输入框、树表、滚动条、提示框和连接状态卡片使用同一套视觉规范
- 图标统一为 slate 线条 + 蓝色强调的线性图标（`icons/`），应用图标为深色 `>_` 标记

## 文件管理

- 连接中、连接失败和连接断开时显示与 SSH 页签一致的中文状态卡片，可重试或关闭标签页
- 目录浏览、删除、重命名、新建目录始终使用 **SFTP**（需要远端启用 SFTP 子系统）
- 上传/下载可在工具栏“传输方式”中选择 **SFTP** 或 **SCP**
  - SFTP：使用 `libssh2_sftp_*`，支持大文件、进度显示和失败清理
  - SCP：使用 `libssh2_scp_send64` / `libssh2_scp_recv2`，调用远端 `scp` 命令，仅支持单个文件
- 选择结果保存在 `QSettings` 的 `fileManager/transferProtocol`，新打开的文件管理页签会沿用

## 原生终端

SSH 页签使用基于 libvterm 的原生终端；VNC 使用原生 `VncViewerWidget`（LibVNCServer + OpenGL）。
`QWebEngineView + xterm.js` 控制台和 noVNC 页面都已移除，构建不再依赖 Qt WebEngine / WebSockets。

- [terminal/README.md](terminal/README.md) —— 组件说明、构建与测试方法
- `TerminalWidget`（[terminal/termwidget.h](terminal/termwidget.h)）：libvterm 解析 + QPainter 渲染
- `NativeConsole`（[nativeconsole.cpp](nativeconsole.cpp)）：SSH 会话页签，`SSHClient` + `TerminalWidget` 的接线
- `LocalConsole`（[localconsole.cpp](localconsole.cpp)）：默认本地命令行页，Unix 使用 `PtyProcess`（`forkpty`），Windows 使用 `COMSPEC`
- 连接中、连接失败和连接断开时，终端上方显示中文状态卡片：给出具体原因、排查建议和技术详情，并提供「重试 / 关闭标签页」操作；原始错误不再打印到终端或宿主控制台
- 终端类型、字体、颜色和回滚行数可在 `设置 → 终端设置` 里调整，即时生效并持久化

```bash
# 单独构建并试用（不依赖 libssh2 / WebEngine）
cmake -S terminal -B build-terminal -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build-terminal
QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --selftest

# 主工程
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
```
