# Flux 学习指南

Flux 是用瑞典语关键字编写的通用编程语言。它可以写普通的过程式程序，也可以把计算
组织成数据流图（DAG）。这份指南从第一次运行开始，一步一步介绍语言的常用部分。
遇到需要精确定义的规则时，请查阅 [Flux 语言规则](Flux语言规则.md)。

## 1. 先运行起来

仓库中已包含编译好的程序。在项目根目录中打开终端浏览器：

```bash
./flux
```

需要重新编译时，按 [README](../README.md) 中“从源码重新编译”的命令操作即可。

初始画面会运行内置的 ETL 示例。底部输入一行瑞典语命令：

```text
exempel 2       # 换到聚合示例
exempel 3       # 换到天气分类示例
hjälp           # 查看命令说明
redigera        # 逐行输入新程序；单独一行 :slut 结束
kör             # 运行编辑区里的源码
avsluta         # 退出
```

也可以把程序保存在 `.flx` 文件中后直接运行：

```bash
./flux run 示例/etl.flx
```

运行一段临时源码：

```bash
./flux eval 'skriv("Hej, Flux!")'
```

`skriv(...)` 是打印语句。Flux 的标识符可以使用瑞典语字母，例如 `ålder` 和 `ökning`。
注释由 `#` 开始，直到行尾。

## 2. 数字、文本和表达式

Flux 的数字只有一种类型：双精度浮点数。字面量可以写整数或带小数点的十进制数：

```flux
skriv(2 + 3 * 4)       # 14：先乘后加
skriv((2 + 3) * 4)     # 20：圆括号改变结合顺序
skriv(5 / 2)           # 2.5
skriv(10 % 3)          # 1
```

文本用双引号包围。`+` 在两个文本之间表示连接：

```flux
variabel namn = "Flux"
skriv("Hej, " + namn + "!")
```

布尔值是 `sant`（真）和 `falskt`（假）；没有值时使用 `inget`。

比较和逻辑运算写作：

| 写法 | 含义 |
|---|---|
| `a == b`、`a != b` | 相等、不等 |
| `a < b`、`a <= b`、`a > b`、`a >= b` | 大小比较 |
| `a och b`、`a eller b` | 与、或（短路求值，结果一定是布尔值） |
| `inte a` | 非 |

条件中的真假规则很宽松：`inget`、`falskt`、数字 `0`、空字符串、空列表和空记录为假，
其他值通常为真。不过 `och`、`eller` 的操作数可以是任意值，右操作数不一定要求写成布尔。

## 3. 变量与赋值

变量必须先用 `variabel` 声明，之后才能重新赋值：

```flux
variabel x = 10
x = x + 5
skriv(x)                # 15
```

使用一个没有声明的变量，或者尝试给未声明变量赋值，都会产生带行号的错误。
需要新的作用域时使用花括号块：块里声明的变量在块结束后不可见，同名变量可以遮蔽外层
变量。

```flux
variabel x = 1
om sant {
  variabel x = 2
  skriv(x)              # 2
}
skriv(x)                # 1
```

## 4. 分支与循环

条件语句写作 `om ... { ... } annars { ... }`。`annars om` 可以连续处理多个条件：

```flux
variabel poäng = 78

om poäng >= 90 {
  skriv("utmärkt")
} annars om poäng >= 60 {
  skriv("godkänd")
} annars {
  skriv("underkänd")
}
```

`medan` 是条件循环，条件为真时反复执行块：

```flux
variabel i = 1
variabel summa = 0
medan i <= 5 {
  summa = summa + i
  i = i + 1
}
skriv(summa)            # 15
```

语言没有 `for`、`break` 或 `continue`。把循环写成 `medan`，并用变量更新退出条件。
每行语句用换行或分号结束；`om`/`medan` 的块花括号后不需要分号。

## 5. 函数

具名函数用 `funktion` 声明。参数放在圆括号里，`retur` 返回值；函数可以调用自己：

```flux
funktion fakultet(n) {
  om n <= 1 {
    retur 1
  }
  retur n * fakultet(n - 1)
}

skriv(fakultet(5))      # 120
```

单表达式函数可以写成箭头形式：

```flux
funktion kvadrat(n) => n * n
skriv(kvadrat(9))       # 81
```

没有执行到 `retur` 的函数返回 `inget`。裸 `retur` 也返回 `inget`。`retur` 后面的
表达式必须从同一行开始，否则它会被当成下一条语句。

匿名函数写成 `funktion(x) => 表达式`，可传给内建函数，也可以放在变量里：

```flux
variabel dubbel = funktion(x) => x * 2
skriv(dubbel(21))       # 42
```

匿名函数会把创建时所在块作用域中的绑定复制下来。具名和匿名函数都可以访问全局变量；
每次调用时形参个数必须和实参个数相同。

## 6. 列表与记录

列表用方括号，索引从 `0` 开始，负数索引从末尾向前数：

```flux
variabel tal = [3, 7, 12]
skriv(tal[0])            # 3
skriv(tal[-1])           # 12
skriv(längd(tal))        # 3
```

记录用花括号，字段名和值用冒号分隔。字段保留书写顺序，可以像变量一样用点号或方括号访问：

```flux
variabel rad = {namn: "Ada", poäng: 91}
skriv(rad.namn)          # Ada
skriv(rad["poäng"])      # 91
skriv(nycklar(rad))      # ["namn", "poäng"]
skriv(värden(rad))       # ["Ada", 91]
```

记录字面量允许的字段名是标识符或字符串；列表和记录都允许一个尾随逗号。等号比较记录
时字段顺序不影响结果。`+` 可以连接两个列表。

### 常用内建函数

| 函数 | 作用 |
|---|---|
| `transformera(lista, f)` | 对每个元素调用 `f`，返回结果列表 |
| `filtrera(lista, f)` | 保留 `f(item)` 为真的元素 |
| `reducera(lista, start, f)` | 从 `start` 开始用 `f(ack, item)` 折叠列表 |
| `summa(lista)`、`längd(x)` | 求和、求长度（字符串按 Unicode 码点数） |
| `område(start, slut)` | 生成从 `start` 到 `slut`（不含终点）的列表 |
| `förena(lista, separator)` | 用分隔符连接列表中的文本表示 |
| `versal(s)`、`gemen(s)` | 转成大写、小写 |
| `absolut(n)`、`rot(n)` | 绝对值、平方根 |
| `text(x)` | 把值转换成文本 |
| `skriv(x)` | 打印并返回 `inget` |
| `läsfil(stig)`、`skrivfil(stig, text)` | 读取/覆盖写入 UTF-8 文本文件 |

例如，对一个范围内的平方数求和：

```flux
variabel a = område(1, 6)                    # [1, 2, 3, 4, 5]
variabel b = transformera(a, funktion(x) => x * x)
skriv(summa(b))                              # 55
```

所有内建函数的参数要求、返回值和边界规则列在
[Flux 语言规则](Flux语言规则.md) 中。

## 7. 文件读写

`läsfil` 返回整个文本文件的内容；`skrivfil` 会覆盖已有文件。相对路径以运行
`flux` 时的当前工作目录为准：

```flux
variabel text = läsfil("示例/meddelande.txt")
skriv(text)
skrivfil("anteckning.txt", "Hej från Flux\n")
```

文件不可读、内容不是合法 UTF-8、写入失败都会产生 `Flux error [line N]: ...`，
且退出码为 1。

## 8. 可选的数据流 DAG

过程式代码之外，还可以用 `källa`（源）、`nod`（节点）和 `sänka`（汇）描述有依赖关系
的计算。下面的程序从列表出发，筛选偶数，计算它们的平方和：

```flux
källa tal = område(1, 11)
nod kvadrater = transformera(tal, funktion(x) => x * x)
nod jämna = filtrera(kvadrater, funktion(x) => x % 2 == 0)
nod total = summa(jämna)

sänka svar = total
skriv(total)             # 220
```

学习时需要记住三点：

1. 节点在被读取时求值，结果会缓存；同一节点只求值一次。
2. 没有被读取的节点不会执行。`källa` 和 `nod` 声明本身不会立刻求值；`sänka` 会在
   执行到它时强制求值，但它不会自动打印，仍需 `skriv(...)`。
3. `källa`、`nod`、`sänka` 只能在顶层出现。它们的名字和顶层的 `variabel`、`funktion`
   共享命名空间，不能重复，也不能使用内建函数的名称。

静态分析会检查顶层 DAG 初始化表达式里的未知名字，并拒绝循环依赖。DAG 与过程式代码
可以写在同一个文件里；处理“读入列表 → 过滤 → 变换 → 汇总”的流程时，用 DAG 更容易
看清每一步。完整规则（包括 `saknat beroende` 检查和惰性求值细节）见
[Flux 语言规则](Flux语言规则.md)。

## 9. 查看代码、错误和调试

- 错误格式是 `Flux error [line N]: 说明`。先看行号，再对照
  [Flux 语言规则](Flux语言规则.md) 中的关键字拼写和语法。
- 在 TUI 中输入 `kör` 重新运行；它会把标准输出或错误信息放进 UTDATA。
- 要查看某个文件的数据流图，可运行 `./flux graph 示例/etl.flx`；结果是包含节点名称、
  类型、行号和依赖的 JSON。
- 常见的第一批错误：
  - 用了 `print` 或 `if`：Flux 使用 `skriv` 和 `om`。
  - 忘了用 `variabel` 声明变量，或给变量赋了不同类型的值之后仍按数字运算符使用。
  - 在顶层写了 `retur`（它只能出现在函数里）。
  - 在函数参数表最后多写了一个逗号（参数列表不允许尾随逗号，但调用和列表可以）。

## 10. 接下来学什么

试着把下面的练习写进 TUI，用 `kör` 看结果：

1. 输出 1 到 20 之间所有偶数的和。
2. 写一个递归函数 `fib(n)`，输出前 10 个斐波那契数。
3. 定义一个包含姓名和分数的记录列表，用 `filtrera` 挑出及格的人，再用 `förena`
   输出名字。
4. 把练习 3 改写成 `källa → nod → sänka`，观察没有在 `skriv` 中使用的节点是否执行。
5. 用 `./flux eval` 触发一次不同格式的错误，读懂错误中的行号和消息。

界面本身由另一门较小的语言 **FVL（Flux View Language）** 写成。想修改 Flux GRAF
的布局或颜色时，请阅读 [FVL 语言规则](FVL语言规则.md)；实现结构见
[架构与实现](架构与实现.md)。
