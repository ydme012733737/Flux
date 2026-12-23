# Flux 解释器（C 版）

这里保存 Flux 与界面语言 FVL 的完整 C11 实现。解释器没有其它语言的版本，
也不调用外置脚本或宿主程序。

## 目录

```text
解释器/
├── C版/
│   ├── 可执行程序/
│   │   └── flux                   构建出的原生机（根目录的 ./flux 是同一程序的副本）
│   ├── 源码/
│   │   ├── Flux核心/              lexer / parser / analyze / eval / graph
│   │   ├── FVL核心/               FVL 的完整 lexer / parser / 求值器
│   │   ├── 公共/                  Arena、UTF-8、缓冲区、数字格式
│   │   └── 命令行与HTTP/          main.c、serve 的 HTTP 服务
│   └── 测试/
│       └── test_fvl.c              FVL 的 C 单元测试
└── README.md
```

命令行界面代码位于 `浏览器/C版/源码`：`tui.c` 负责 ANSI 终端浏览器，`browser.c` /
`gfx.c` 负责自绘图形浏览器。它们和解释器共用同一份 `FvlLayout` 与 `FluxApp`。
完整的模块说明见 [../文档/架构与实现.md](../文档/架构与实现.md)。

## 构建

仓库已经包含编译好的可执行程序：

- `flux`（项目根）以及它的原位置 `解释器/C版/可执行程序/flux`
- `Flux.app`（macOS 应用包）

需要从 C 源码重新编译时，可执行 [根目录 README](../README.md) 中“从源码重新编译”
给出的单条 `clang` 命令。仓库不包含宿主脚本或代码生成器；编译器
直接用 C11 模式处理所有 `.c` 文件并链接系统框架。

## 代码入口

- 命令行参数解析：`解释器/C版/源码/命令行与HTTP/main.c`
- Flux 源码执行入口：`Flux核心/eval.c` 的 `flux_execute_full()`
- FVL 布局执行入口：`FVL核心/fvl.c` 的 `fvl_run()`
- 依赖图 JSON：`Flux核心/graph.c` 的 `flux_graph_json_n()`

### 常用命令

```bash
./flux                       # 进入 Flux GRAF 终端浏览器
./flux ui --dump             # 输出一帧纯文本 90×24
./flux ui --check            # 求值内嵌 FVL 并输出布局摘要和 steps
./flux ui --source           # 输出编译进二进制的 FVL 布局程序
./flux eval 'skriv(1 + 2 * 3)'
./flux run 示例/etl.flx
./flux graph 示例/etl.flx
./flux render --out frame.ppm --width 900 --height 620
./flux browser               # 打开原生自绘窗口
./flux serve --port 8117     # 本地纯文本 / JSON API
```

示例和语言说明分别在 [../示例/](../示例/) 与 [../文档/](../文档/)。

## C 单元测试

测试源在 `解释器/C版/测试/test_fvl.c`，直接链接 `公共/common.c` 和
`FVL核心/fvl.c`；编译命令见根 README 的“开发与测试”。它验证 FVL 的词法、语法、
作用域、递归、整数溢出、调用深度、布局元素、样式/色调引用和重复 id 等规则。

图形界面的原生窗口输入测试在 [../浏览器/README.md](../浏览器/README.md) 中说明。

## 运行约定

- `flux` 的默认输出编码为 UTF-8；错误消息对 Flux 使用瑞典语（例如
  `Flux error [line 3]: delning med noll`）。
- `läsfil`、`skrivfil` 的路径相对于当前工作目录。
- 程序的交互状态不保存到磁盘；每次运行都从内嵌的示例与界面布局开始。
- 退出码：Flux 语言/参数错误为 1，FVL 错误为 2，成功为 0；交互式 `avsluta`
  或窗口关闭也为 0。
