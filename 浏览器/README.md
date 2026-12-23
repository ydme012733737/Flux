# Flux GRAF 浏览器

Flux 自带一个终端浏览器和一个完全自绘的原生图形浏览器。它不依赖 WebView、
HTML/JS/CSS、Canvas 或外部浏览器；图形窗口里的每个像素都来自本目录的 C 代码。
窗口的标题、地址条、按钮、文字、间距、颜色和元素顺序由 **FVL** 布局程序决定，
布局程序也编译在 C 可执行文件中。

![Flux GRAF 原生窗口](截图/Flux-GRAF窗口.png)

## 入口

- **双击 `Flux.app`**（在项目根目录）：打开原生自绘窗口，无终端脚本。
- `./flux` 或 `./flux ui`：进入 90×24 的 ANSI 终端浏览器。
- `./flux browser`：从命令行打开同一个原生窗口。
- `./flux render --out 图片.ppm --width 900 --height 620`：不打开窗口，把同一帧
  画成 P6 PPM 图片；可加 `--example 1..4` 与 `--keys` 作离线按键回放。

## 界面命令

终端与图形浏览器接受同一组瑞典语命令：

| 命令 | 作用 |
|---|---|
| `kör` | 运行当前源码，结果写入 UTDATA |
| `exempel N` | 载入并运行内置示例 1–4（`etl.flx`、`aggregate.flx`、`weather.flx`、`team.flx`） |
| `rensa` | 清空 UTDATA |
| `hjälp` | 显示命令/快捷键帮助 |
| `redigera` | 编辑源码；终端用 `:slut` 结束，图形窗口用 `Esc` 保存 |
| `avsluta` | 退出浏览器 |

图形窗口里：

- 普通模式下字符进入底部输入行；`Enter` 执行，`Backspace` 删除一个 Unicode 码点，
  `Tab` 插入两个空格，`Esc` 清空输入行；
- 帮助浮层由 `hjälp` 或 `?` 打开，`Esc` 或 `Enter` 关闭；
- 编辑浮层由 `redigera` 打开，`Enter` 换行，`Backspace` 删除，`Tab` 两个空格，
  `Esc` 保存并返回；
- `Cmd-Q`（⌘Q）或关闭窗口退出，退出码 0。

终端模式用 `:slut` 结束逐行编辑；不进入 raw mode，所以 `Ctrl-C` 按终端默认行为
终止进程。stdout 不是终端时会自动输出无 ANSI 的纯文本帧。

## 源码

```text
浏览器/
├── C版/
│   ├── 源码/
│   │   ├── embedded.c / embedded.h    FVL 布局程序和四个内置示例的 C 字符串
│   │   ├── tui.c / tui.h              FVL → ANSI/纯文本字符网格、终端交互循环
│   │   ├── browser.c / browser.h      自绘窗口、命令分发、离线 PPM 渲染和 --keys
│   │   ├── gfx.c / gfx.h              RGBA 缓冲区、CoreGraphics/CoreText、NSWindow、PPM
│   │   ├── graphjson.c / graphjson.h  读取图 JSON 用于 GRAFINDEX 和依赖列表
│   ├── 测试/
│   │   └── test_gfx_input.c           原生 NSWindow/NSEvent 输入自测
│   └── 打包/
│       └── Info.plist                 Flux.app 的应用元数据
├── 截图/
│   └── Flux-GRAF窗口.png
└── README.md
```

窗口和 TUI 共用 `浏览器/C版/源码/browser.c` 的 `browser_paint()` 与
`解释器/C版/源码/FVL核心/fvl.c` 产生的同一个 `FvlLayout`。FVL 布局源程序名为
`frontend.fvl`（逻辑程序名，源文本没有单独存放为外部文件），它以 C 字符串
`FLUX_UI_FVL_SOURCE` 存放在 `embedded.c` 中，可以运行 `./flux ui --source` 查看。
修改布局程序后把它重新写回 `embedded.c`
的字符串即可；`./flux ui --check` 会验证实际的 43 个组件、15 个样式、16 个色调、
6 条 wire 和求值步数。

### 渲染链路

1. `gfx_canvas_new()` 分配 `w*h*4` 的 RGBA 内存，交给 `CGBitmapContextCreate`。
2. `gfx_fill`、`gfx_line`、`gfx_rounded` 通过 CoreGraphics 画底色、分隔线、圆角
   卡片和按钮。
3. `gfx_text`、`gfx_text_bold`、`gfx_text_fit` 通过 CoreText 把 Menlo 字体的
   Unicode 文本画进同一块位图；`gfx_text_width` 用于布局和截断。
4. `browser_paint()` 先读 FVL 布局，再按模式叠加帮助或编辑浮层；窗口与
   `render --out` 走这一条路径。
5. `gfx_run_window()` 在 C 代码中通过 Objective-C 运行时调用创建 `NSWindow`、
   `NSImageView` 和 `NSEvent` 循环，没有 `.m`/`.mm` 文件。键盘事件从
   `NSEvent -characters` 的 NSString 取 UTF-8，再交给浏览器状态机。

## 构建与检查

仓库已经包含根目录下的 `Flux.app` 和原生 `flux`。重新编译的命令见
[根目录 README](../README.md) 的“从源码重新编译”；界面程序已嵌入 C 字符串，
因此构建不需要外置 `.fvl` 文件或脚本。可以直接做下面的运行检查：

```bash
./flux ui --dump             # 纯文本 90×24
./flux ui --dump --width 100 --height 30
./flux ui --check
./flux render --out frame.ppm --width 900 --height 620
```

原生窗口输入自测的源码是 `C版/测试/test_gfx_input.c`。它需要已登录的 macOS 图形
会话，以及和主程序相同的 AppKit/CoreGraphics/CoreText 链接参数；根 README 的
“开发与测试”说明了如何编译这种 C 测试。窗口绘制、事件循环和 PPM 渲染的内部结构见
[../文档/架构与实现.md](../文档/架构与实现.md)；界面语言规则见
[../文档/FVL语言规则.md](../文档/FVL语言规则.md)。
