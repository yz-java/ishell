# ishell

<h3>ishell是一个跨平台"Unix/Linux命令行、VNC、RDP、文件管理"工具，可以运行在Windows 、Linux（Ubuntu、统信UOS、Deepin）、 Mac 平台。</h3>

## GUI

  ![FILE MANAGER GUI](https://raw.githubusercontent.com/yz-java/ishell/dev/edit.png)

  ![FILE MANAGER GUI](https://raw.githubusercontent.com/yz-java/ishell/dev/gui-filemanager.png)

  ![mac GUI](https://raw.githubusercontent.com/yz-java/ishell/dev/gui-mac.png)

  ![ubuntu GUI](https://raw.githubusercontent.com/yz-java/ishell/dev/gui-ubuntu.png)

  ![GUI](https://raw.githubusercontent.com/yz-java/ishell/dev/gui.png)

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
- 连接中、连接失败和连接断开时，终端上方显示中文状态卡片：给出具体原因、排查建议和技术详情，并提供「重试 / 关闭标签页」操作；原始错误不再打印到终端或宿主控制台
- 终端类型、字体、颜色和回滚行数可在 `设置 → 终端` 里调整，即时生效并持久化

```bash
# 单独构建并试用（不依赖 libssh2 / WebEngine）
cmake -S terminal -B build-terminal -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build-terminal
QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --selftest

# 主工程
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
```
