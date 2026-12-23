# FVL 语言规则

FVL（Flux View Language）是 Flux GRAF 界面和图形层使用的独立前端语言。本文件给出它
的完整词法、EBNF 语法、类型、作用域、内建原语和布局校验规则。Flux 本身的语法见
[Flux 语言规则](Flux语言规则.md)，界面的实现见 [浏览器说明](../浏览器/README.md)。

FVL **不是 Flux 的语法糖**：关键字、运算符、作用域行为、错误文本和求值器都不同。
整个界面程序 `frontend.fvl` 作为 C 字符串 `FLUX_UI_FVL_SOURCE` 编译在
`浏览器/C版/源码/embedded.c` 中；`./flux ui --source` 原样打印它，
`./flux ui --check` 对它求值并输出实际布局摘要。

## 1. 字符、注释与 token

- source 必须为合法 UTF-8，否则报 `source is not valid UTF-8`。
- 换行、空格以及 Unicode 空白都只是空白，**不承担 Flux 中 `NL` 的语法作用**。每条以 `let`、`set`、`return`、表达式结尾的语句都必须有 `;`。
- `#` 到行尾是注释。没有块注释。
- 词（`WORD`）：首字符是 `cp_is_alpha(cp)` 或 `_`，后续是 `cp_is_alnum(cp)` 或 `_`（**不包含** Flux 允许的组合附加符）。词法阶段不保留 `let` 等关键字，由 parser 根据上下文比较词的值。
- 整数（`INT`）：一位或多位 ASCII 十进制数字，解析为有符号 64 位整数 `i64`。**没有负号字面量**（`-` 是 unary 运算符）、没有小数、没有指数。数字后紧跟字母或 `_` 报 `invalid number literal`；超出 `i64` 范围报 `number literal is too large`。
- 字符串（`STRING`）：双引号内不能出现原始换行。支持的转义与 Flux 相同：`\n`、`\t`、`\r`、`\\`、`\"`；未知转义报 `unknown string escape '\\x'`，未闭合报 `unterminated string literal`。
- 符号（`SYMBOL`）：`==` `!=` `<=` `>=` `&&` `||`，以及单字符 `{ } ( ) [ ] , = + - * / % < > ! ;`。
- 其他字符报 `unexpected character '...'`。

## 2. 程序与语句

一个 FVL 程序**必须以 `sheet` 声明开头**，并且只能有这一个 sheet；随后是若干语句直到 `EOF`。

```ebnf
program = "sheet", STRING, INT, INT, ";", { statement }, EOF ;

statement = let_stmt | set_stmt | if_stmt | while_stmt
          | fn_stmt | return_stmt | expr_stmt ;

let_stmt   = "let", WORD, "=", expr, ";" ;
set_stmt   = "set", WORD, "=", expr, ";" ;
if_stmt    = "if", expr, block, [ "else", ( if_stmt | block ) ] ;
while_stmt = "while", expr, block ;
fn_stmt    = "fn", WORD, "(", [ params ], ")", block ;
return_stmt = "return", [ expr ], ";" ;
expr_stmt  = expr, ";" ;
block      = "{", { statement }, "}" ;
params     = WORD, { ",", WORD } ;
```

- `sheet "标题" 列数 行数;` 的两维必须都是正整数（`> 0`）；否则报 `sheet width and height must be positive`。`sheet` 前的注释/空白允许。
- 整个程序**没有 `NL` token**，因此可以在任何空白处换行，但语句结尾的 `;` 不能省略。`block` 自身的 `}` 后没有分号要求；`if ... {} else if ... {}` 形式合法。没有无条件独立 `{}` 块语句。
- 函数/调用参数列表**不允许尾随逗号**；`fn f() {}`、`f()` 合法。
- 没有表达式赋值语句（`x = 1;` 本身是语法错误，要写 `set x = 1;`）；`let` 和 `set` 的变量名必须是单独一个 `WORD`。
- `fn` 可以出现在任何 `statement` 位置（包括块与循环内），但函数被插入的是**一个全局函数表**，不是块局部函数；运行时重复定义同名函数报错。递归调用在函数定义插入表之后才可发生；调用未定义函数会尝试内建，之后报 `unknown function '...'`。没有闭包、函数值或匿名函数。
- `return` 可以出现在顶层语法位置，但顶层执行时返回值会导致 `'return' cannot be used outside a function`。
- `let`/`set` 中使用 `true`、`false`、`none` 作为变量名可以在词法上出现，但表达式 primary 会优先把它们解释成布尔/空字面量，因此无法按变量读取；应避免使用这些名字。

## 3. 表达式与优先级

```ebnf
expr = or_expr ;

or_expr        = and_expr, { "||", and_expr } ;
and_expr       = equality, { "&&", equality } ;
equality       = comparison, { ( "==" | "!=" ), comparison } ;
comparison     = additive, { ( "<" | "<=" | ">" | ">=" ), additive } ;
additive       = multiplicative, { ( "+" | "-" ), multiplicative } ;
multiplicative = unary, { ( "*" | "/" | "%" ), unary } ;
unary          = ( "-" | "!" ), unary | primary ;

primary = INT
        | STRING
        | "true" | "false" | "none"
        | WORD, [ "(", [ expr, { ",", expr } ], ")" ]
        | "(", expr, ")" ;
```

- 所有二元运算左结合。优先级从低到高：`||` → `&&` → `== !=` → `< <= > >=` → `+ -` → `* / %`，再高是一元 `- !` 和 primary。
- 函数调用只允许**裸词后跟 `(`**，不支持调用表达式结果（不存在一等函数）。如果同名函数已定义，调用优先解析为用户函数，否则解析内建函数；所以用户函数可以覆盖同名内建函数。
- `&&`、`||` 只接受布尔操作数，按布尔短路，返回布尔；`!` 只接受布尔；`if`/`while` 条件也必须是真正的布尔，不提供 Flux 的真值规则。
- `==`、`!=` 可比较任意值：类型不同则不相等（返回 false/true，不报错）；数、文本、布尔、`none` 同类型按值比较。没有列表/记录/函数值。
- `< <= > >=` 只接受两个数字；否则报错（FVL 不支持文本大小比较）。
- `+` 可以是两个数字相加或两个文本连接；类型不匹配报错。其他 `- * / %` 只接受数字。
- 所有整数运算使用 `i64` 并检查溢出：`number overflow`；`/` 和 `%` 的除数为 0 报 `division by zero`。`INT64_MIN / -1` 等也按溢出报错。
- `str(x)` 是内建函数，而**不是**通用的自动字符串转换：数字输出十进制，文本原样，`true`/`false`/`none` 输出对应小写词。

## 4. 作用域、函数调用与限制

- 顶层有一个初始作用域。每次执行 `block` 都会推入一个新作用域并退出时弹出。函数调用推入一个作用域放入参数，然后直接在该作用域执行函数体，不再额外包一层；函数体里的 `let` 与参数处于同一作用域。
- 查找变量从当前活跃作用域栈的最内层向外逐帧查找，包含**动态**的调用者作用域（不是词法闭包）。因此被调用函数可以读取调用点所在块里的局部变量，除非同名的内层绑定遮蔽它。函数没有声明式闭包。
- `let name = expr;`：先求值，再在当前**最内层作用域**声明；目前作用域已有同名变量时报 `variable 'name' is already declared in this scope`。外层同名变量可以被遮蔽。
- `set name = expr;`：先求值，再从内向外寻找最近的已有绑定并更新；找不到报 `cannot assign to undefined variable 'name'`。
- 函数实参个数必须精确等于形参个数，否则报 `function '...' expects N argument(s), got M`。函数定义允许形参重名（解析器不检查）；调用时按参数顺序写入同一作用域，后出现的同名参数会覆盖前面参数的值。
- `return` 使当前函数调用立即返回；在 `while` 和嵌套 `block` 中通过控制流向外传播。`return;` 返回 `none`；函数执行到末尾返回 `none`。顶层 `return` 报错。
- 资源限制：每执行一个语句和每求值一个表达式都递增 `steps`，超过 **5,000,000** 报 `step limit exceeded (possible infinite loop)`；递归调用深度在调用前检查下限为 **200**，再调用报 `call depth limit exceeded (possible infinite recursion)`。
- 内建共有 6 个：`tone`、`style`、`component`、`wire`、`str`、`length`。它们都返回值 `none`（`str`/`length` 除外）。

## 5. FVL 内建函数与布局校验

### `tone(namn, "#rrggbb")`

- 两个参数都必须是文本；颜色必须正好 7 个字节，以 `#` 开头，后 6 位均为 ASCII 十六进制数字。格式不对报 `invalid colour '...': expected #rrggbb`。
- 同名 `tone` 后声明覆盖前声明。

### `style(namn, fg, bg, border, bold)`

- `namn` 必须是文本；`fg`、`bg`、`border` 每个是文本或 `none`（文本表示后面会校验的色调名）；`bold` 必须是布尔。
- 同名 style 覆盖旧定义。`finish` 阶段校验所有使用的色调名。

### `component(kind, id, x, y, w, h, label, style, action, data, align, border, note, glyph)`

**恰好 14 个实参，顺序如上。**（这个顺序在旧文档中已有列出，本版再次与求值器逐项核对。）

| # | 参数 | 要求 |
|---|---|---|
| 0 | `kind` | 文本，只能是 `ruta`、`yta`、`panel`、`text`、`knapp`、`flik`、`fält`、`redigerare`、`graf`、`index`、`utdata`、`lampa`、`status`、`adress` 之一 |
| 1 | `id` | 文本且非空；全表重复 id 在 `finish` 报错（消息包含先声明它的行号） |
| 2–5 | `x, y, w, h` | 非负整数（单元格数）或形如 `"NN%"` 的文本；百分号字符串去掉末尾 `%` 后必须是非负 `i64`，负的百分比或负数报错 |
| 6 | `label` | 文本 |
| 7 | `style` | 文本；空字符串表示不引用 style；非空则必须在 `finish` 时能找到同名 style |
| 8 | `action` | 文本，原样保存 |
| 9 | `data` | 文本，原样保存 |
| 10 | `align` | 文本，只能是 `vänster`、`mitten`、`höger` |
| 11 | `border` | `true`、`false` 或 `none` |
| 12 | `note` | 文本 |
| 13 | `glyph` | 文本 |

- 未知 kind 报 `unknown component kind '...'`；空 id 报 `component id must not be empty`；错误 align 报 `component align must be vänster, mitten or höger, got '...'`；错误 border 类型报 `component border must be true, false or none, got ...`。
- 所有 length 非数字/百分比或为负时按位置名报错。`component` 只是在求值时追加元素；**引用存在性和重复 id 延后到整个程序求值结束的 `finish` 检查**。
- 组件发出顺序就是绘制顺序（后面的组件覆盖前面）。

### `wire(namn, mål)`

- 两个参数都必须为文本，追加到 wire 列表；wire 名称不要求唯一，也暂不检查 target。`finish` 不校验 wire。

### `str(värde)`

- 恰好 1 个参数。数字转十进制 `i64` 文本；文本保持原样；布尔输出 `true`/`false`；`none` 输出 `none`。返回文本。

### `length(text)`

- 恰好 1 个参数，且必须是文本；返回 Unicode 码点数量（不是 UTF-8 字节数），类型是数字。

### `finish` 校验与布局结果

每个 FVL 程序求值结束前检查：

1. 每个 `component(style != "")` 的 style 必须存在；
2. 组件 id 不得重复；
3. 每个 style 的 `fg`、`bg`、`border` 中非 `none` 的色调名必须在当前 `tones` 中存在（即使 style 当前没被任何组件使用也检查）。

校验失败是带行号的 `FvlError`，退出码为 2。成功后产出的 `FvlLayout` 包含：

- `title`（sheet 标题）、`cols`、`rows`；
- 所有 tone（RGB 三元组）、style（可选 fg/bg/border、bold、声明行）、component（所有几何/内容字段以及 border 是否给出的标记）、wire；
- `steps`（求值计数）。

shape/name 计数（如 43 个组件、15 个样式、16 个色调、6 条 `wire`）由嵌入的 `FLUX_UI_FVL_SOURCE` 实际求值得到，不是写死在渲染器里的。修改 `浏览器/C版/源码/embedded.c` 中的程序字符串后，`flux ui --check` 和界面会随之变化。

## 6. FVL 错误与已知边界

- 词法/解析错误通常使用英文消息（`expected ';' after the let statement, found ...`）；运行时错误也使用英文（`undefined variable ...`），与 Flux 的瑞典语错误不同。格式统一为 `FVL error [line N]: message`。
- 错误行号来自当前 token/表达式/语句的行；字符串未闭合错误使用字符串开始行；字符串含未知转义也报开始行。
- 没有数组、记录、用户自定义复合类型、模块、导入、文件 I/O、异常、断点或增量更新；FVL 只有整数、文本、布尔和 `none`。
- 函数没有词法闭包（见 4.）；变量查找是动态作用域。这一点是当前实现的语义，不是“看似像 C 函数”的静态作用域。
- `x/y/w/h` 的百分比不做 0–100 范围限制，也不做几何合法性校验（例如 `w` 为 0 或百分比超过 100 都能通过 `component`）。几何解释由两个渲染器按终端/画布尺寸完成；宽高为 0 的元素不绘制。
- 用户函数名可以覆盖内建函数名；`finish` 校验的是实际存放在 style 表中的定义，tones/styles 同名后写覆盖先写。
