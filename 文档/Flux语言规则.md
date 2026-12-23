# Flux 语言规则

本文件是 Flux（`.flx`）的语言参考，按随附的 C 解释器逐条说明词法、EBNF 语法、优先级、
作用域、数据流 DAG、内建函数和错误规则。想先动手写程序，请从
[Flux 学习指南](Flux学习指南.md) 开始；实现结构见
[架构与实现](架构与实现.md)。

## 1. 字符、注释与空白

- 源文件按 UTF-8 解码；非法 UTF-8 在第 1 行报错。
- `#` 开始一条行注释，直到下一个换行符；没有块注释。
- 空格、制表符 `\t` 和回车 `\r` 被忽略。`\n` 产生一个 `NL` token，**不是**普通空白：它参与语句分隔。
- 标识符首字符是 Unicode 字母（`cp_is_alpha`）或 `_`；后续字符是 Unicode 字母、数字、`_` 或组合附加符 U+0300–U+036F。因此 `ålder`、`ökning`、`ÅÄÖ` 都是合法标识符。
- 以下词是保留关键字，必须小写：

  `källa` `nod` `sänka` `funktion` `variabel` `om` `då` `annars` `medan`
  `retur` `sant` `falskt` `inget` `och` `eller` `inte`

- **英语词不是关键字。** `source`、`node`、`sink`、`print`、`if`、`else`、`while`、`function`、`fn`、`return`、`var`、`let` 会作为普通标识符进行词法分析。解析器仅在“语句以该标识符开头”时给出瑞典语改写提示（如 `'source' är inte ett Flux-nyckelord; ...`）。它们不是保留字整体禁止使用。

## 2. 数字与字符串字面量

```ebnf
number = digit, { digit }, [ ".", digit, { digit } ] ;
```

- 数字的字面量语法只包含 ASCII 十进制数字和可选的“点后至少一位数字”。没有指数形式、十六进制、下划线、前导小数点或尾随小数点。符号不是字面量的一部分，`-3` 是 `-` 对 `3` 的一元运算。
- 数字值统一为 IEEE-754 双精度 `f64`。字符 `.` 若后面没有数字，会作为字段访问 token 处理（例如 `1.` 后面缺少字段名时是语法错误）。
- 字符串使用双引号 `"..."`，不能直接跨行。唯一支持的转义序列是：

  `\n`（换行）、`\t`（制表）、`\r`（回车）、`\\`（反斜杠）、`\"`（双引号）。

  没有 `\u`、`\x`、`\0` 或单引号字符串；未知转义会在词法阶段报错。未闭合字符串报 `osträngad strängliteral`，跨行字符串报 `osträngad strängliteral (radbrytning inuti strängen)`。

## 3. 运算符与分隔符

| 类别 | token |
|---|---|
| 算术 | `+` `-` `*` `/` `%` |
| 比较 | `==` `!=` `<` `<=` `>` `>=` |
| 逻辑 | `inte`（前缀） `och`（短路与） `eller`（短路或） |
| 结构 | `(` `)` `[` `]` `{` `}` `,` `:` `.` `;` |
| 绑定 | `=`（赋值/声明）、`=>`（函数箭头） |
| 空白/分隔 | `NL`、`;` |

`!` 不是 Flux 的否定运算符：单独的 `!` 报错并提示使用 `inte`；`!=` 是合法的复合 token。`&&`、`||` 也不是 Flux 的运算符（它们是 FVL 的运算符）。

## 4. 语句与块

```ebnf
program = { separator }, [ statement, { separator_1, statement } ], { separator } ;
block   = "{", { separator }, [ statement, { separator_1, statement } ],
          { separator }, "}" ;
separator   = NL | ";" ;
separator_1 = separator, { separator } ;
```

也就是说：语句之间必须有至少一个换行或分号；开头和结尾可以有多余的分隔符。`block` 的花括号内同理。块本身没有分号结尾。

```ebnf
statement = decl | var_decl | func_decl | if_stmt | while_stmt
          | return_stmt | print_stmt | assignment | expr_stmt ;

decl       = ( "källa" | "nod" | "sänka" ), IDENT, "=", { NL }, expr ;
var_decl   = "variabel", IDENT, "=", { NL }, expr ;
assignment = IDENT, "=", { NL }, expr ;
expr_stmt  = expr ;

func_decl = "funktion", IDENT, params,
            ( "=>", { NL }, expr | block ) ;

if_stmt    = "om", { NL }, expr, { NL }, block,
             [ { NL }, "annars", { NL }, ( if_stmt | block ) ] ;
while_stmt = "medan", { NL }, expr, { NL }, block ;

return_stmt = "retur", [ expr ] ;

/* 仅当 skriv 后面紧接 "(" 时，这个语句才有专门的打印形式；中间不能有换行。 */
print_stmt = "skriv", "(", { NL }, expr, { NL }, ")" ;
```

关键细节：

1. **`retur` 的值必须在同一行开始。** 如果 `retur` 后的下一个 token 是 `NL`、`;`、`}` 或 `EOF`，解析为不带值的 `retur`（返回 `inget`）。因此 `retur` 换行后再写表达式会变成两个语句，而不是返回值。
2. `if_stmt` 的 `om` 后、条件后、`annars` 后以及嵌套 `om` 前允许换行。`annars om` 的写法无需额外花括号；`annars` 前也允许换行。`annars` 不会捕获分号（`;` 不是 `{ NL }`）。
3. `while` 的 `medan` 后和条件后允许换行。循环体必须是块。
4. 普通赋值只接受 `IDENT = expr`，没有复合赋值，也不支持 `xs[0] = ...` 或 `obj.field = ...` 作为左值；这种输入会因 `=` 处出现不属于表达式的 token 而解析失败。
5. `skriv(...)` 特殊打印语句只接受**恰好一个**表达式，不支持尾随逗号。若要把 `skriv` 当作普通函数值使用，可以不写紧邻的 `(`（见 6. 内建函数）。`skriv()` 或 `skriv(1, 2)` 会按 `print_stmt` 解析并报错。
6. `funktion namn(a) => expr` 是具名函数简写，`expr` 变成隐式 `retur expr`。箭头后的换行允许；`params` 与 `=>` 或 `{` 之间不允许换行。
7. 匿名函数表达式只在表达式位置出现，语法见下。`funktion` 后面紧跟 `(` 时是匿名函数；后跟名字时是具名函数声明。

### 参数与实参列表

```ebnf
params = "(", { NL },
         [ IDENT, { { NL }, ",", { NL }, IDENT }, { NL } ],
         ")" ;

call_suffix = "(", { NL },
              [ expr, { { NL }, ",", { NL }, expr }, { NL },
                [ ",", { NL } ] ],
              ")" ;
```

- 具名函数和匿名函数的 `params` 都允许在左括号后、逗号前后以及右括号前换行。
- **参数列表不允许尾随逗号。**
- **函数调用 `call_suffix` 允许一个尾随逗号**，例如 `f(1, 2,)`。空括号 `f()` 合法。

## 5. 表达式、优先级与结合性

由低到高：

```ebnf
expr = or_expr ;

or_expr      = and_expr, { "eller", { NL }, and_expr } ;
and_expr     = equality, { "och", { NL }, equality } ;
equality     = comparison, { ( "==" | "!=" ), { NL }, comparison } ;
comparison   = additive, { ( "<" | "<=" | ">" | ">=" ), { NL }, additive } ;
additive     = multiplicative, { ( "+" | "-" ), { NL }, multiplicative } ;
multiplicative = unary, { ( "*" | "/" | "%" ), { NL }, unary } ;
unary        = ( "-" | "inte" ), { NL }, unary | postfix ;
postfix      = primary, { call_suffix | index_suffix | field_suffix } ;
index_suffix = "[", { NL }, expr, { NL }, "]" ;
field_suffix = ".", IDENT ;
```

结合性与换行：

- 上述所有二元层都是**左结合**，包括 `==`、`!=`、`<`、`<=`、`>`、`>=`。所以 `1 < 2 < 3` 的语法树是 `(1 < 2) < 3`，运行时因布尔值与数字比较而报错；`1 == 2 == falskt` 则合法。
- 一个二元运算符后允许换行，再写右操作数；换行不能让运算符从下一行“续接”上一行（例如 `1` 换行后以 `+ 2` 开头会解析失败）。
- 一元 `-` 与 `inte` 高于乘除、低于后缀调用/索引/字段。`inte` 可重复，`- - 1` 也合法。一元运算符后允许换行。
- `postfix` 链左结合：`f(x)[0].namn` 表示先调用、再索引、再取字段。调用/索引/字段前不能插换行。
- 匿名函数表达式和 `om` 表达式也属于 `primary`，见下。

```ebnf
primary = number
        | string
        | "sant" | "falskt" | "inget"
        | IDENT
        | "(", { NL }, expr, { NL }, ")"
        | list
        | record
        | if_expr
        | fn_expr ;

list = "[", { NL }, [ expr, { { NL }, ",", { NL }, expr }, { NL },
                              [ ",", { NL } ] ], "]" ;

record = "{", { NL },
         [ field, { { NL }, ",", { NL }, field }, { NL },
           [ ",", { NL } ] ], "}" ;
field = ( IDENT | string ), ":", { NL }, expr ;

if_expr = "om", { NL }, expr, { NL }, "då", { NL }, expr,
          { NL }, "annars", { NL }, expr ;

fn_expr = "funktion", "(", { NL },
          [ IDENT, { { NL }, ",", { NL }, IDENT }, { NL } ],
          ")", "=>", { NL }, expr ;
```

- 列表与记录字面量允许在 `[`/`{` 后、逗号前后、`]`/`}` 前换行；**允许尾随逗号**。记录字段名可以是标识符或字符串，键与 `:` 之间不能换行，`:` 后可以换行。
- 记录字段可以重名。实现按字面量顺序保留所有字段，`längd` 计入所有字段，字段访问/索引返回**第一个**同名键的值。`nycklar`/`värden` 也按原顺序返回。
- `om ... då ... annars ...` 表达式的各段都允许换行。`annars` 与最近一个尚未闭合的 `om` 配对；嵌套 `om ... då om ... annars ... annars ...` 按递归下降规则结合。
- `funktion(x) => expr` 的匿名函数必须写 `=>`，且 `)` 后不能换行到 `=>`。
- 圆括号允许内部换行。

## 6. 求值语义与作用域

- **值类型**：`inget`、布尔、数字（`f64`）、字符串、列表、记录、具名/匿名函数、内建函数。
- **真假值**（用于 `om`、`medan`、`och`、`eller`、`inte`）：
  `inget` 假；`falskt` 假；数字 `0` 假；空字符串/空列表/空记录假；函数值真；其他为真。
- `och`、`eller` 一定返回布尔值并短路。`inte` 对真值取反返回布尔。若两者都求值，右操作数也按真值规则解释，而不要求它是布尔值。
- `+` 只允许“数字 + 数字”“字符串 + 字符串”“列表 + 列表”（后者连接列表）；不会隐式做字符串拼接。其他组合报错。
- `- * / %` 只接受数字；其中 `/` 和 `%` 的右操作数为 `0.0`（包括 `-0.0`）时报 `delning med noll`。`%` 是浮点余数运算（`fmod` 语义，结果符号与被除数一致）。`f64` 运算本身可能产生 `inf`/`NaN`，不额外把溢出当作错误。
- 比较 `< <= > >=` 只接受“两个数字”或“两个字符串”。字符串按 UTF-8 字节序比较。
- `==`、`!=` 支持所有类型且不会抛错：不同运行时类型不相等；列表逐元素递归比较；记录**忽略字段顺序**做键值比较；函数值只有在是同一个匿名/具名函数对象时相等，内建函数按名字比较。`inget == inget` 为真。
- 索引：
  - 列表：`lista[i]`，`i` 必须是有限整数值；负数从末尾计数；越界报 `listindex ... ligger utanför längden ...`。
  - 字符串：`text[i]` 按 Unicode 码点（code point）计数，返回指向该码点的单码点字符串；负数从末尾计数。不是按 UTF-8 字节或字素簇。
  - 记录：`post[i]` 要求字符串键；等价于字段查找。
  - `obj.fält` 只对记录合法，找不到字段报错。
- 变量声明 `variabel x = expr`：
  - 在最外层（顶层）把名字放入全局变量表；在块/函数中把名字追加到当前块作用域的新绑定。
  - 顶层同名重复在静态分析阶段报 `dubblettdeklaration`。嵌套块内同名声明不会报错；同一作用域重复声明时后一个绑定遮蔽前一个（查找/赋值取最后一项）。赋值 `x = ...` 寻找**最近的活动作用域**中的绑定，找不到才找全局；都没有则报 `okänd variabel`。
  - 赋值不会自动声明变量。
- 具名函数 `funktion f(params) { ... }`：
  - 函数名放入程序级函数表，在其声明语句执行时生效；递归调用在函数体执行前已经可以找到自己。
  - 函数按值捕获**声明时**当前块作用域的全部绑定的快照（不捕获全局变量表）；全局变量在调用时动态查找。函数体里的 `variabel` 在参数所在作用域内追加绑定；`om`/`medan` 的块再增加一层作用域。
  - 匿名函数 `funktion(x) => expr` 创建时捕获当时块作用域的绑定快照。捕获的是值拷贝；跨调用不会保留对捕获绑定的修改，不提供共享可变闭包状态。全局变量仍是共享的。
  - 形参个数必须与实参个数相等，否则运行时报错。具名/匿名函数参数重名在解析阶段报 `dubblettparameter`。
- `retur expr` 从具名函数返回；裸 `retur` 返回 `inget`。函数执行到末尾没有 `retur` 时也返回 `inget`。顶层执行 `retur` 报 `'retur' kan bara användas inuti en funktion`。
- 没有 `bryt`/`continue`、模块、异常、类、`for` 等语句；循环与递归的终止由用户程序负责（实现未设置 Flux 的递归深度上限，极端递归可能耗尽调用栈）。
- 输出：`skriv(expr)` 语句及内建 `skriv(x)` 打印 `display(x)` 后换行。字符串的 `display` 是原始文本；其他值的 `display` 等于 `repr`。`repr` 中字符串带双引号并转义 `\"`、`\\`、换行、回车、制表；列表用 `[...]`，记录用 `{nyckel: värde, ...}`；`inget`/`sant`/`falskt` 按字面显示。

## 7. 顶层静态分析、DAG 与执行

执行依次经过四个阶段：**词法 → 语法 → 静态分析 → 执行**。静态分析发生在任何用户代码执行之前。

### 7.1 顶层名字

- 只登记顶层的 `källa`、`nod`、`sänka`、`variabel`、`funktion` 名字。
- 这些顶层名字共用一个平面命名空间，必须两两不同；名字若等于任意内建函数名（见 7.4），在顶层声明时报 `... är reserverat för en inbyggd funktion`。
- 块内的 `variabel`/`funktion` 名字不参与这套顶层登记；它们在运行时按上面的作用域规则处理。

### 7.2 依赖扫描（`saknat beroende`）

静态分析会遍历以下表达式的标识符：

1. 每个顶层 `källa`/`nod`/`sänka` 的**初始化表达式**；
2. 每个顶层、解析为 `print_stmt` 的 `skriv(expr)` 的表达式。

遍历时：

- 匿名函数形参在函数体范围内视为已绑定；记录字段名、字段访问名、调用目标以外的名字不算标识符依赖。
- 其他 `IDENT` 必须是：某个顶层登记名、或内建函数名。否则报 `saknat beroende: okänt namn '...'`（带行号）。
- 不会对顶层 `variabel` 初始化、普通赋值、顶层条件/循环内部、具名函数体等递归做这项未知名字扫描；这些位置的未知名字可能到运行时才报 `okänt namn ... vid utvärderingen`。

依赖扫描得到的“已知名称”包括顶层过程式变量和函数；但建图时**只保留 DAG 声明（`källa`/`nod`/`sänka`）作为真正的边**。引用过程式变量/具名函数不进入依赖图 JSON 的 `deps`。

### 7.3 图与循环

- 节点是每个顶层 DAG 声明；依赖按初始化表达式中首次出现的顺序去重，自引用也会形成依赖并因此构成环。
- 有环时报 `cirkulärt beroende: a -> b -> ... -> a`，行号是环上第一个声明的行；没有环则继续。
- 分析只验证图可拓扑排序，**不**按拓扑顺序执行声明。实际求值是惰性的、带 memoization：
  - `källa` 和 `nod` 声明本身在执行到对应语句时不求值；
  - 当表达式求值读到某个 DAG 名字（包括在 `sänka` 初始化中、在后续过程式代码中、在顶层 `skriv` 中）才求值该节点；
  - 同一节点只求值一次，结果缓存；失败则整个程序失败；若求值期间再次进入正在求值的节点，报 `cirkulärt beroende vid utvärderingen av ...`；
  - 从未被读到的节点不会执行，因此其中的副作用（如 `skriv`）也不会发生；
  - `sänka` 是唯一会“在执行到声明位置时主动强制求值”的 DAG 种类；它只强制求值，**不会自动打印**，也没有其他特殊运行时语义。
- 因为节点求值发生在实际执行顺序中，若节点表达式引用一个尚未执行到的顶层 `variabel` 或 `funktion` 名字，静态检查不会报错（若该名字被登记），运行时可能报未知名字。用前先声明相应过程式名字即可。
- `källa`、`nod`、`sänka` 都是同一类惰性计算声明；种类只影响图 JSON 的 `kind` 字段、`sänka` 的主动求值，以及界面上的显示。语言不强制 `källa` 为纯数据源、`nod` 无副作用。

### 7.4 内建函数

内建函数名是一等标识符（可以作为值读取/调用），但**不能作为顶层声明名**。共 17 个：

| 函数 | 参数 | 结果与规则 |
|---|---|---|
| `transformera(lista, f)` | 2 | 对每个元素调用 `f(item)`，返回结果列表 |
| `filtrera(lista, f)` | 2 | 对每个元素调用 `f(item)`，保留结果为真的元素，返回原元素列表 |
| `reducera(lista, start, f)` | 3 | 从 `start` 开始对每项做 `acc = f(acc, item)`，返回最终 `acc` |
| `summa(lista)` | 1 | 列表中数字之和；空列表为 `0` |
| `längd(x)` | 1 | 列表元素数、字符串 Unicode 码点数或记录字段数 |
| `område(...)` | 1–3 个数字 | 产生数字列表，见下 |
| `text(x)` | 1 | `display(x)` 的字符串形式（字符串原样，其他值用 `repr`） |
| `skriv(x)` | 1 | `display(x)` 加换行后返回 `inget`；可当函数值调用 |
| `förena(lista, avskiljare)` | 2 | 对每个元素做 `display` 后用字符串分隔符连接 |
| `nycklar(post)` | 1 | 返回字段名字符串列表（原声明顺序） |
| `värden(post)` | 1 | 返回字段值列表（原声明顺序） |
| `versal(s)` / `gemen(s)` | 1 | 字符串大写/小写；当前 C 实现按 UTF-8 locale 对码点作简单大小写映射 |
| `absolut(n)` | 1 | `abs(n)` |
| `rot(n)` | 1 | 平方根；要求 `n >= 0`，否则报错 |
| `läsfil(stig)` | 1 | 读整个文件并返回字符串；必须可读且内容为合法 UTF-8，否则带行号报错 |
| `skrivfil(stig, text)` | 2 | 以覆盖方式把字符串写入文件，返回 `inget`；失败带行号报错 |

`område` 精确规则：

- 参数个数为 1、2 或 3：`område(slut)` 等价于 `område(0, slut, 1)`；`område(start, slut)` 等价于 `område(start, slut, 1)`；`område(start, slut, steg)`。
- 结果为在满足 `(steg > 0 && aktuell < slut) || (steg < 0 && aktuell > slut)` 时依次加入 `aktuell`，然后 `aktuell += steg` 的列表。**终止值不计入**；`steg` 不能为 `0`，否则报错。
- 如果 `steg` 方向与 `start`/`end` 不匹配，结果是空列表。
- 为防止无限生成，实现设有 1,000,000 个结果的安全阈值；在尝试产生第 1,000,000 个值时就报 `område gav för många värden (gräns 1000000)`。因此成功的 `område` 列表最多包含 999,999 个值。
- 参数不是数字、列表不是列表、回调不能调用、参数个数不对等都在运行时按类型/参数个数报错（消息为瑞典语）。

`läsfil` 读取的是完整字节内容并校验 UTF-8；文件中可以包含 U+0000。求值器保留
输出的显式长度，CLI `run` 和 HTTP `/api/run` 按长度写出（在终端/图形界面的文本
单元里，不可打印控制字符仍可能显示不出来）。

### 7.5 退出码与错误

- Flux 的语法/静态/运行时错误格式为 `Flux error [line N]: ...`（stderr，退出码 1）；`ui` 的尺寸参数错误也用 `Flux error [line 0]: ...`。
- FVL 的错误格式为 `FVL error [line N]: ...`（stderr，退出码 2）。
- `flux eval`、`flux run` 成功时只输出程序 `skriv` 的内容，不附加其他文本。
