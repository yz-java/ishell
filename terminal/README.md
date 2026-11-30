# terminal —— ishell 的原生终端组件

`ishell` 的 SSH 页签使用这个原生终端：**libvterm 0.3.3（MIT）负责解析与屏幕模型，
QPainter 负责绘制**。旧的 `QWebEngineView + xterm.js` 控制台（`WebConsole`）
和 noVNC 页面都已从工程中删除，项目不再依赖 Qt WebEngine / WebSockets。

![demo](docs/terminal-demo.png)

输入法预编辑（IME preedit）叠加绘制，带下划线与预编辑光标：

![ime](docs/terminal-ime.png)

终端类型、字体、颜色与回滚设置（`设置 → 终端`）：

![settings](docs/terminal-settings.png)

## 目录结构

```
terminal/
  libvterm/             上游 0.3.3 源码裁剪版（只保留 src/ 与 include/）
  termwidget.h/.cpp     TerminalWidget：输入 / 渲染 / 字形缓存 / IME / 回滚 / 选择 / 鼠标上报
  termpalette.h         xterm 256 色表与 VTermColor -> QColor 转换
  demo/main.cpp         term-demo：交互、截图、本地 pty、自检、渲染基准
  demo/ptyprocess.*     forkpty + QSocketNotifier（Unix 本地 shell）
nativeconsole.h/.cpp    根目录：SSHClient + TerminalWidget 组成的 SSH 会话页签
```

`terminal/` 可以单独构建，不依赖 libssh2 / WebEngine。

## 构建

直接构建主工程即可：

```bash
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build
```

只构建终端组件（更快，适合改渲染逻辑时验证）：

```bash
cmake -S terminal -B build-terminal -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build-terminal
```

## 运行 demo

```bash
./build-terminal/term-demo                       # 内置演示 + 按键回显（核对 keymap）
./build-terminal/term-demo --shell               # 本地 pty 跑 $SHELL，验证 pty 链路
./build-terminal/term-demo --screenshot out.png  # 离屏渲染一帧并退出（无显示器可用）
./build-terminal/term-demo --preedit "nihao 你好" # 模拟输入法预编辑，观察叠加渲染
./build-terminal/term-demo --settings            # 终端字体/字号设置对话框
./build-terminal/term-demo --bench 120 --geometry 1600x1000   # 渲染基准（ms/帧）
./build-terminal/term-demo --selftest            # 键盘 / IME / UTF-8 / resize / 回滚 / 滚动条断言
./build-terminal/term-demo --ptytest             # forkpty 往返测试
./build-terminal/term-demo --script dump.bin     # 回放捕获的字节流
./build-terminal/term-demo --font "Sarasa Mono SC" --size 12
```

无显示器时加 `QT_QPA_PLATFORM=offscreen`。

## 终端设置

`设置 → 终端` 打开 `TerminalSettingsDialog`：

- **终端类型**：可选 XTerm 256 色、XTerm、Screen 256 色、Screen、VT220、VT100、ANSI，
  对应 SSH pty 请求中发送的 `TERM` 值。默认 `xterm-256color`，与 libvterm 的
  256 色 / 备用屏 / 鼠标 / OSC 52 能力最匹配；更保守的类型可用于兼容老式远端程序
- 字体下拉框只列出**等宽字体**（含等宽中文字体），当前字体即使在字体库里没被标记为等宽也会保留
- 字号 6–48 pt，预览区实时显示示例文本和换算后的单元格尺寸/列数行数
- **文字颜色 / 背景色**：点击颜色按钮打开 `QColorDialog`，预览区实时使用选中的配色；
  确定后通过 `TerminalSettings::colorsChanged` **即时应用到所有已打开的终端**
- **回滚行数** 0–100000（0 = 不保留历史），下面实时估算内存占用（按当前列数 × 每行 40 字节）
- 确定后写入 `QSettings`（`terminal/termType`、`terminal/fontFamily`、`terminal/fontSize`、
  `terminal/foregroundColor`、`terminal/backgroundColor`、`terminal/scrollbackLines`）。
  字体/颜色/回滚通过 `TerminalSettings::fontChanged` / `colorsChanged` /
  `scrollbackLinesChanged` **即时应用到所有已打开的终端**；终端类型在 pty 请求时发送，
  因此只对**新建 SSH 会话**生效（`termTypeChanged` 信号可用于展示状态）
- 选择的中文字体如果自带 CJK 字形就直接用它绘制宽字符，否则回退到自动缩放的 CJK 字体

`TerminalSettings` 的 `defaultFont()` 就是"首次运行/恢复默认"用的字体选择逻辑，
与 `TerminalWidget` 的默认字体同源，避免两处维护候选列表。

## 与 SSH 的接线

`TerminalWidget` 只认字节，不关心传输层：

| 方向 | 成员 | 说明 |
|---|---|---|
| 远端 → 屏幕 | `feed(const QByteArray&)` | 任意分块，跨块的半个 UTF-8 字符会被缓存 |
| 屏幕 → 远端 | signal `input(const QByteArray&)` | 键盘 / 鼠标 / 粘贴生成的字节 |
| 窗口尺寸 | signal `sizeChanged(int cols, int rows)` | 接 `SSHClient::setChannelRequestPtySize(rows, cols)` |
| 标题 | signal `titleChanged(const QString&)` | OSC 0/2 |
| 响铃 | signal `bell()` | BEL |

`sizeChanged` → 远端 pty 尺寸通过 `SSHClient::setChannelRequestPtySize()` 传递。该调用是
**线程安全**的：请求先入队，由 SSH 会话线程在轮询循环里用 `libssh2_channel_request_pty_size()`
应用（`EAGAIN` 重试），因此连接建立前的尺寸变化不会丢，也不会在 GUI 线程里碰 libssh2。
轮询超时是 50ms，窗口拖动时远端能及时收到 `SIGWINCH`。应用成功时会打印 `pty size -> 列 x 行`。

`NativeConsole`（[nativeconsole.cpp](../nativeconsole.cpp)）按这张表接好了；`SSHClient` 提供
`channelDataBytes(QByteArray)` 原始字节信号与 `writeBytes(const QByteArray&)`，
旧的 `readChannelData(QString)` / `exec(QString)` 仍保留（内部转为队列写入）。

## 已实现

- VT 解析、主/副屏、光标、滚动区、SGR（16/256/真彩色）、粗体/斜体/下划线/删除线/反显/隐藏
- 中文等宽处理：优先用等宽中文字体；找不到时按 2 列宽自动缩放绘制
- **IME 预编辑**：叠加绘制在光标处（下划线 + 预编辑光标位置），提交后转为终端输入，
  失焦/取消时清除；候选窗口位置由 `inputMethodQuery(ImCursorRectangle)` 提供
- **字形缓存**：每个 (字形, 前向色, 粗细, 列宽, DPR) 渲染一次到 `QPixmap` 后复用，
  滚动/整屏重绘不再逐格做文字排版
- 可配置的回滚缓冲（0–100000 行，默认 2000；`std::deque` 精确裁剪、O(1) 淘汰最旧行）、
  滚动条、滚轮、`sb_pushline/sb_popline/sb_clear`
- 选区（拖拽/双击/三击/全选）、复制粘贴（`CLIPBOARD` + 中键粘贴）、bracketed paste
- 鼠标上报（1000/1002/1003/1006）、焦点上报、光标闪烁与形状、标题
- OSC 52 写剪贴板
- 键盘映射走 libvterm（DECCKM、修饰键、F1–F12、小键盘）
- `Tab` / `Shift+Tab` 保留给远端 shell（命令补全 / 反向补全），不参与 Qt 的焦点链切换
- **输入即回底**：翻到历史后，按键 / IME 提交 / 粘贴 / 鼠标上报都会立即回到最新一行；
  `Shift+PageUp/PageDown` 翻页、`Ctrl+Shift+Home/End` 到顶/底（不发给应用）
- **备用屏幕隔离**：vim/less/tmux 切到备用屏（1049）时自动回底并清除选区，
  备用屏内的滚动不会写入回滚区（libvterm 只在主屏调 `sb_pushline`）
- **鼠标上报与选择共存**：应用开启鼠标上报时，普通点击/滚轮发给应用，
  `Shift+左键` 选择文本、`Shift+滚轮` 翻回滚区（xterm 约定）
- 渲染按脏行/脏矩形重绘，8ms 合帧，避免逐字节重绘

## 性能

`--bench` 在 211×43 的网格（约 9000 个单元格）上整屏渲染 120 帧：

| 场景 | ms/帧 |
|---|---|
| 字形缓存开启（默认） | **1.6** |
| 缓存关闭（`TERMWIDGET_NO_GLYPH_CACHE=1`） | 11.0 |

约 **6.8 倍** 提升，滚动与 `cat` 大文件时的整屏重绘从"接近掉帧"变成有充足余量。
缓存上限 4096 条，超出后整体清空重新填充（极端真彩色场景下会退化，但不会无限增长）。

## 已知限制（后续可做）

- 预编辑的 `TextFormat` 属性（输入法自带的局部高亮）未逐段渲染，统一按下划线绘制
- 每个单元格仍是一次 `drawPixmap`（已无排版开销），但没有字形图集/批量合批
- 没有搜索、没有超链接（OSC 8）、没有 sixel/kitty 图形协议
- 选区拖到窗口边缘不会自动滚动
- 回滚区 reflow 后选区坐标未做重映射
- OSC 52 查询（终端向应用返回剪贴板内容）未实现
- Windows 本地 shell 需要 ConPTY，demo 的 `--shell` 仅 Unix；SSH 路径不受影响

## 关于 UTF-8 分块（踩过的坑）

libvterm 在 UTF-8 模式下把 `encoding[0..3]` 和 `encoding_utf8` 都初始化成 UTF-8 解码器，
但 `on_text()` 会**根据文本段首字节**选择实例：首字节是 ASCII 时用 `encoding[gl_set]`，
是高位字节时才用 `encoding_utf8`。两套实例的解码状态互相独立，
所以"`A` + 半个汉字"这种分块会解码失败并输出 `U+FFFD`。

`TerminalWidget::feed()` 因此在入口处缓存不完整的 UTF-8 尾部（`completeUtf8Prefix`），
只把完整序列交给 libvterm。`term-demo --selftest` 里有对应的回归用例。

## 测试

```bash
QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --selftest   # 24 项断言
QT_QPA_PLATFORM=offscreen ./build-terminal/term-demo --ptytest    # pty 往返
```

后续建议接入 `vttest` 和录制的 `.cast` 回放做更全面的验收。
