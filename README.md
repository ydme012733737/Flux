# Flux

Flux 是一门用瑞典语关键字编写的通用编程语言。它既支持变量、循环、递归函数、
闭包、列表、记录和文件读写的**过程式**程序，也支持用 `källa`（源）、`nod`（节点）、
`sänka`（汇）描述的**数据流 DAG**。项目还包括一套独立的界面语言 **FVL** 和一个
完全自绘的专用浏览器 **Flux GRAF**。

解释器、FVL 布局引擎、终端界面、图形窗口、文字光栅化和 HTTP 服务全部由 **C11**
实现。项目只有一个本机可执行文件和可双击的 macOS 应用包，没有网页、浏览器引擎、
其它语言的解释器或运行时宿主。

![Flux GRAF 原生窗口](浏览器/截图/Flux-GRAF窗口.png)

## 快速开始

仓库中已经包含编译好的原生程序，不需要先安装构建工具：

```bash
./flux                                 # 进入 ANSI 终端浏览器
./flux ui --dump                       # 输出一帧纯文本界面（90×24）
./flux eval 'skriv(1 + 2 * 3)'         # 7
./flux run 示例/etl.flx                # 运行示例程序
./flux graph 示例/etl.flx              # 输出依赖图 JSON
./flux render --out 画面.ppm --width 900 --height 620
open Flux.app                          # 或在 Finder 双击 Flux.app，打开自绘图形窗口
```

界面图形部分使用 macOS 自带的 AppKit、Foundation、CoreGraphics、CoreText 框架。
终端界面、语言核心和 HTTP API 不依赖任何第三方包。

## 仓库结构

```text
.
├── README.md                        项目入口
├── LICENSE                          MIT 许可证
├── .gitignore
├── flux                             可直接执行的命令行入口
├── Flux.app                         可双击的 macOS 原生应用包
├── 文档/
│   ├── Flux学习指南.md              从第一次运行到写函数的教程
│   ├── Flux语言规则.md              完整词法、EBNF 与语义参考
│   ├── FVL语言规则.md               Flux GRAF 界面语言参考
│   └── 架构与实现.md                数据流、模块职责和扩展入口
├── 解释器/
│   ├── README.md
│   └── C版/
│       ├── 可执行程序/flux           本机可执行程序原位置
│       ├── 源码/
│       │   ├── Flux核心/             lexer.c、parser.c、analyze.c、eval.c、graph.c
│       │   ├── FVL核心/              fvl.c、fvl.h
│       │   ├── 公共/                 common.c、common.h
│       │   └── 命令行与HTTP/         main.c、server.c、server.h
│       └── 测试/test_fvl.c           FVL 的 C 单元测试
├── 浏览器/
│   ├── README.md
│   ├── C版/
│   │   ├── 源码/                     tui、browser、gfx、embedded、graphjson
│   │   └── 测试/test_gfx_input.c     原生窗口输入自测
│   └── 截图/Flux-GRAF窗口.png
└── 示例/
    ├── etl.flx
    ├── aggregate.flx
    ├── weather.flx
    ├── team.flx
    ├── procedur.flx
    └── meddelande.txt
```

根目录的 `flux` 和 `解释器/C版/可执行程序/flux` 是同一个程序的两份构建输出；
示例统一放在 [示例/](示例/)。界面布局和四个内置示例的文本均已嵌入 C 源码，
仓库中没有生成它们所需的脚本或中间文件。

## 从源码重新编译

在当前 macOS 和 Apple clang 环境中，从项目根目录执行下面的命令，即可把随附的 C
源文件重新编译成原生机。整个命令行只调用 C 编译器和系统链接器：

```bash
clang -std=c11 -O2 -g -Wall -Wextra -Werror \
  -Wno-deprecated-declarations -Wno-cast-function-type-mismatch \
  -I解释器/C版/源码/公共 -I解释器/C版/源码/Flux核心 \
  -I解释器/C版/源码/FVL核心 -I解释器/C版/源码/命令行与HTTP \
  -I浏览器/C版/源码 \
  -x c \
  解释器/C版/源码/公共/common.c \
  解释器/C版/源码/Flux核心/analyze.c \
  解释器/C版/源码/Flux核心/eval.c \
  解释器/C版/源码/Flux核心/graph.c \
  解释器/C版/源码/Flux核心/lexer.c \
  解释器/C版/源码/Flux核心/parser.c \
  解释器/C版/源码/FVL核心/fvl.c \
  解释器/C版/源码/命令行与HTTP/main.c \
  解释器/C版/源码/命令行与HTTP/server.c \
  浏览器/C版/源码/browser.c \
  浏览器/C版/源码/embedded.c \
  浏览器/C版/源码/gfx.c \
  浏览器/C版/源码/graphjson.c \
  浏览器/C版/源码/tui.c \
  -framework AppKit -framework Foundation -framework CoreGraphics \
  -framework CoreText -lpthread \
  -o 解释器/C版/可执行程序/flux

cp 解释器/C版/可执行程序/flux flux
cp 解释器/C版/可执行程序/flux Flux.app/Contents/MacOS/Flux
codesign --force --sign - Flux.app
```

`-x c` 强制按 C 语言处理全部输入。编译时间通常在一两秒以内；`Flux.app` 使用已有的
`Info.plist` 和系统 ad-hoc 签名，不需要资源文件、包管理步骤或生成器。

## 文档：先学，再查

| 想做的事 | 打开 |
|---|---|
| 第一次认识 Flux，边读边写程序 | [Flux 学习指南](文档/Flux学习指南.md) |
| 查一个关键字的精确语法、作用域、DAG 或内建函数 | [Flux 语言规则](文档/Flux语言规则.md) |
| 修改界面的布局/颜色，或学习 FVL 语言 | [FVL 语言规则](文档/FVL语言规则.md) |
| 了解 C 模块如何协作、从哪里加入新功能 | [架构与实现](文档/架构与实现.md) |
| 了解终端/原生窗口的命令和渲染路径 | [浏览器说明](浏览器/README.md) |

### Flux 速览

```flux
# 过程式计算
variabel summa = 0
variabel i = 1
medan i <= 5 {
  summa = summa + i
  i = i + 1
}
skriv(summa)                 # 15

# 函数
funktion fakultet(n) {
  om n <= 1 {
    retur 1
  }
  retur n * fakultet(n - 1)
}
skriv(fakultet(5))          # 120

# 可选的数据流 DAG
källa tal = [1, 2, 3, 4]
nod kvadrater = transformera(tal, funktion(x) => x * x)
sänka total = summa(kvadrater)
skriv(total)                 # 30
```

关键字为瑞典语：`variabel`、`om`/`annars`、`medan`、`funktion`、`retur`、
`sant`/`falskt`/`inget`、`och`/`eller`/`inte`、`källa`/`nod`/`sänka`。英语词
（如 `if`、`while`、`print`）不是关键字。17 个内建函数为：

`transformera`、`filtrera`、`reducera`、`summa`、`längd`、`område`、`text`、
`skriv`、`förena`、`nycklar`、`värden`、`versal`、`gemen`、`absolut`、`rot`、
`läsfil`、`skrivfil`。

完整语法（包括换行位置、尾随逗号规则和优先级）见 [文档](文档/)。语言示例可以
直接通过 `./flux run 示例/<名字>.flx` 运行，或粘贴进终端浏览器编辑区。

## 解释器与命令行

同一可执行程序提供多个入口：

| 命令 | 作用 |
|---|---|
| `flux` 或 `flux ui` | 打开 Flux GRAF ANSI 终端浏览器 |
| `flux ui --dump [--width N --height N]` | 输出一帧无 ANSI 的纯文本界面 |
| `flux ui --source` | 打印内嵌的 FVL 界面程序 |
| `flux ui --check` | 求值 FVL，输出组件、样式、色调、wire 数量与 steps |
| `flux browser` | 打开原生自绘浏览器 |
| `flux render --out F.ppm` | 无窗口渲染一帧；支持 `--width`、`--height`、`--example`、`--keys` |
| `flux run FILE.flx` | 执行 Flux 文件 |
| `flux eval 'SOURCE'` | 执行命令行中的 Flux 源码 |
| `flux graph FILE.flx` | 打印依赖图 JSON |
| `flux serve [--port N]` | 在 `127.0.0.1:8117` 或指定端口提供本地 HTTP API |
| `flux --help` | 列出入口和瑞典语 TUI 命令 |

### 终端浏览器命令

| 输入 | 作用 |
|---|---|
| `kör` | 运行编辑区源码，结果写入 UTDATA |
| `exempel N` | 载入并运行内置示例 1–4 |
| `rensa` | 清空 UTDATA |
| `hjälp` | 显示命令说明 |
| `redigera` | 逐行输入源码；单独输入 `:slut` 返回 |
| `avsluta` | 退出 |

stdin/stdout 不是终端时，`flux ui` 会自动使用纯文本帧，适合用管道或脚本驱动。
终端至少需要支持 UTF-8 和制表符方框字符；默认 90×24，最小 80×24，可通过
`--width`/`--height` 或 `COLUMNS`/`LINES` 调整。详细操作见 [浏览器说明](浏览器/README.md)。

## FVL 与专用浏览器

**Flux View Language（FVL，`.fvl`）** 是一门命令式界面语言，不是 Flux 的语法糖。
它有自己的词法分析、递归下降语法分析、AST、作用域和求值器，支持 `let`、`set`、
`if`、`while`、`fn`、`return`、字符串连接、递归函数，以及：
`tone`、`style`、`component`、`wire`、`str`、`length` 六个内建原语。

整个界面（16 个色调、15 个样式、43 个组件、6 条 wire，以及四个示例行）由
`FLUX_UI_FVL_SOURCE` 求值得到。这份 FVL 源码以 C 字符串存放在
`浏览器/C版/源码/embedded.c`；不需要外置 `.fvl` 文件即可运行。你可以用
`./flux ui --source` 查看它、用 `./flux ui --check` 验证它。组件几何/文本、样式
和状态都来自同一份 `FvlLayout`，终端字符栅格和图形窗口共用该布局。

图形浏览器是原生 `NSWindow`。`gfx.c` 用 C 分配 RGBA 帧缓冲并通过
CoreGraphics/CoreText 绘制矩形、圆角卡片和 Menlo 文字，再生成 `NSImage` 显示。
窗口处理 Cmd-Q、关闭按钮、Enter、Backspace、Tab、Esc 等键盘输入；帮助与编辑都是
自绘浮层。没有 HTML、CSS、JavaScript、Canvas、WebView 或浏览器引擎。
详见 [浏览器/README.md](浏览器/README.md) 与 [FVL 语言规则](文档/FVL语言规则.md)。

## HTTP API

`./flux serve --port 8117` 只监听 `127.0.0.1`，每连接一个线程，HTTP/1.1、
`Connection: close`、无 TLS，请求体上限 2 MiB：

| 请求 | 返回 |
|---|---|
| `GET /api/health` | `ok` |
| `GET /` | 纯文本使用说明，不是 HTML |
| `GET /api/ui` | FVL 布局纯文本摘要；响应头 `X-Frontend: fvl-1.0` |
| `POST /api/run` | 执行请求体 Flux 源码，头 `X-Lang-Status: ok` 或 `error`；语言错误仍为 HTTP 200 |
| `POST /api/graph` | 依赖图 JSON；响应 `X-Lang-Status: ok` |
| 其它路径 | 404 |

非 UTF-8 的 POST 请求体返回 400。API 直接调用解释器的 C 函数，不通过子进程，
也不返回网页。

## 自包含性

- `flux` 和 `Flux.app/Contents/MacOS/Flux` 是原生 Mach-O 程序。`Flux.app` 内只有
  可执行文件、`Info.plist` 和 ad-hoc 签名，没有启动脚本或外置布局文件。
- FVL 布局程序、16 个色调、15 个样式、43 个组件、6 条 wire 和四个内置示例都在
  `浏览器/C版/源码/embedded.c` 的 C 字符串里；即使从别处单独复制 `flux`，这些
  功能仍能启动。
- `示例/` 是可选的学习与运行样例；内置的 `exempel 1..4` 不读取这个目录。
- 仓库不包含宿主脚本、代码生成器或外置界面源文件。运行时的 `flux` 不调用任何
  脚本解释器；源码只包含 C 文件、头文件、文档、示例，以及组成 `Flux.app` 所必需
  的系统应用元数据。
- `Flux.app` 在 Finder 中因位于 `.app` 包内且无参数而进入图形模式；项目根的
  `./flux` 无参数时进入终端模式。

## 开发与测试

FVL 的 C 单元测试可以直接用下面的命令编译。它只链接公共模块和 FVL 核心；运行后
输出 `89 checks, 0 failures`（或 `0 failures`）并以退出码 0 结束：

```bash
clang -std=c11 -O1 -g -Wall -Wextra -Werror -I解释器/C版/源码/公共 \
  -I解释器/C版/源码/FVL核心 \
  解释器/C版/源码/公共/common.c 解释器/C版/源码/FVL核心/fvl.c \
  解释器/C版/测试/test_fvl.c -o /tmp/test_fvl && /tmp/test_fvl
```

原生窗口输入自测是 [浏览器/C版/测试/test_gfx_input.c](浏览器/C版/测试/test_gfx_input.c)。
它会短暂打开 640×420 窗口，向本进程的 NSApplication 投递 `exempel 2`、Enter 和
Cmd-Q 共 11 个真实 NSEvent，最后以退出码 0 自动关闭。没有 macOS 图形会话时不必运行：

```bash
clang -std=c11 -O1 -g -Wall -Wextra -Werror \
  -Wno-deprecated-declarations -Wno-cast-function-type-mismatch \
  -I解释器/C版/源码/公共 -I浏览器/C版/源码 \
  解释器/C版/源码/公共/common.c 浏览器/C版/源码/gfx.c \
  浏览器/C版/测试/test_gfx_input.c \
  -framework AppKit -framework Foundation -framework CoreGraphics \
  -framework CoreText -lpthread -o /tmp/test_gfx_input && /tmp/test_gfx_input
```

代码风格：核心与公共模块使用 C11、`-Wall -Wextra -Werror`；新增 C 文件时把源路径加到
“从源码重新编译”的 clang 命令中，并确认新增的头文件包含路径也存在。详细扩展入口
见 [架构与实现](文档/架构与实现.md)。

## 已知边界

- 图形窗口和 `flux render` 需要 macOS 的 AppKit/CoreGraphics/CoreText；随附的编译
  命令只面向 macOS。不提供 Linux/Windows 的图形后端。
- 图形窗口固定为 1020×700 内容区域；离线渲染可用 `--width/--height` 调整画布
  （最小 640×420）。
- 终端字符网格按 Unicode 码点各占一列，不处理东亚宽字符或组合字形的双列宽度；
  没有鼠标、滚动、撤销/重做或原生文本选择。
- Flux 没有 `for`、`break`、`continue`、模块、异常、类、`xs[0] = ...` 左值赋值或
  字段更新；数字统一为 `f64`，没有递归深度保护。
- `versal`/`gemen` 按 UTF-8 locale 做简单大小写映射；不保证特殊的一对多映射。
  字符串索引按 Unicode 码点，而不是字素簇。
- `område` 在尝试产生第 1,000,000 个值时报告上限错误，因此最大成功结果是 999,999 项。
- `läsfil`、`skrivfil` 的相对路径以进程当前工作目录为准，不是以 `.flx` 文件所在目录。
- FVL 没有闭包、记录、数组、文件 I/O；变量查找是动态作用域，函数表是全局的。
  精确规则见 [FVL 语言规则](文档/FVL语言规则.md)。
- HTTP 服务只用于本地开发与自动化，无 TLS、无连接池，每连接一线程。

## 许可

本项目以 [MIT 许可证](LICENSE) 发布。
