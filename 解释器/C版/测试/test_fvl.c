#include "common.h"
#include "fvl.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0;
static int failures = 0;

#define CHECK(condition, label)                                             \
    do {                                                                    \
        checks++;                                                           \
        if (!(condition)) {                                                 \
            failures++;                                                     \
            fprintf(stderr, "  FAIL %s (%s:%d)\n", label, __FILE__, __LINE__); \
        }                                                                   \
    } while (0)

static bool evaluate(const char *source, FvlLayout *layout, FvlError *error) {
    fvl_error_init(error);
    return fvl_run(source, layout, error);
}

static bool expect_error(const char *source, int line, const char *fragment,
                         const char *label) {
    FvlLayout layout;
    FvlError error;
    fvl_error_init(&error);
    bool ok = fvl_run(source, &layout, &error);
    CHECK(!ok, label);
    if (!ok) {
        CHECK(error.line == line, label);
        CHECK(error.message != NULL &&
                  strstr(error.message, fragment) != NULL,
              label);
    }
    if (ok) fvl_layout_free(&layout);
    fvl_error_free(&error);
    return !ok;
}

static void test_imperative_sheet(void) {
    const char *source =
        "sheet \"test\" 40 12;\n"
        "tone(\"ink\", \"#010203\");\n"
        "style(\"label\", \"ink\", none, none, false);\n"
        "fn fact(n) { if n <= 1 { return 1; } return n * fact(n - 1); }\n"
        "let i = 0;\n"
        "while i < 3 {\n"
        "  component(\"text\", \"n-\" + str(i), 0, i, 10, 1, \"rad \" + str(fact(i)), \"label\", \"\", \"\", \"vänster\", none, \"\", \"\");\n"
        "  set i = i + 1;\n"
        "}\n"
        "wire(\"run\", \"POST /api/run\");\n";
    FvlLayout layout;
    FvlError error;
    bool ok = evaluate(source, &layout, &error);
    CHECK(ok, "imperative FVL builds a sheet");
    if (!ok) {
        fprintf(stderr, "    %s\n", error.message);
        fvl_error_free(&error);
        return;
    }
    CHECK(layout.title.len == 4 && memcmp(layout.title.data, "test", 4) == 0,
          "sheet title");
    CHECK(layout.cols == 40 && layout.rows == 12, "sheet dimensions");
    CHECK(layout.tone_count == 1 && layout.tones[0].r == 1 &&
              layout.tones[0].g == 2 && layout.tones[0].b == 3,
          "tone colour");
    CHECK(layout.style_count == 1 && fvl_find_style(&layout, "label") != NULL,
          "named style");
    CHECK(layout.element_count == 3, "three components");
    if (layout.element_count == 3) {
        CHECK(str_eq_cstr(layout.elements[0].id, "n-0"), "component id from expression");
        CHECK(str_eq_cstr(layout.elements[1].label, "rad 1"), "recursive fact in label");
        CHECK(str_eq_cstr(layout.elements[2].label, "rad 2"), "loop builds labels");
    }
    CHECK(layout.wire_count == 1 &&
              str_eq_cstr(layout.wires[0].target, "POST /api/run"),
          "wire");
    CHECK(layout.steps > 10, "evaluation tick counter");
    fvl_layout_free(&layout);
    fvl_error_free(&error);
}

static void test_conditionals_and_short_circuit(void) {
    const char *source =
        "sheet \"s\" 10 4;\n"
        "let a = 0;\n"
        "if 2 < 3 && !(false || 4 / 2 != 2) { set a = 7; } else { set a = 9; }\n"
        "if false && 1 / 0 == 0 { set a = 99; }\n"
        "if true || 1 / 0 == 0 { set a = a + 1; }\n"
        "component(\"text\", \"x\", a, 0, 4, 1, str(a), \"\", \"\", \"\", \"vänster\", none, \"\", \"\");\n";
    FvlLayout layout;
    FvlError error;
    bool ok = evaluate(source, &layout, &error);
    CHECK(ok, "conditionals evaluate");
    if (ok) {
        CHECK(layout.element_count == 1, "conditionals build one component");
        if (layout.element_count == 1) {
            CHECK(layout.elements[0].x.kind == FVL_CELLS &&
                      layout.elements[0].x.value == 8,
                  "if/else, arithmetic and short circuit");
            CHECK(str_eq_cstr(layout.elements[0].label, "8"), "str(number)");
        }
        fvl_layout_free(&layout);
    }
    fvl_error_free(&error);
}

static void test_lengths_and_optional_attributes(void) {
    const char *source =
        "sheet \"s\" 10 4;\n"
        "tone(\"paper\", \"#fffaf0\");\n"
        "style(\"card\", \"paper\", none, none, true);\n"
        "component(\"ruta\", \"wide\", 0, 0, \"100%\", 1, \"\", \"card\", \"\", \"\", \"vänster\", false, \"\", \"\");\n";
    FvlLayout layout;
    FvlError error;
    bool ok = evaluate(source, &layout, &error);
    CHECK(ok, "lengths and optional attributes evaluate");
    if (ok) {
        CHECK(layout.element_count == 1, "wide panel exists");
        if (layout.element_count == 1) {
            FvlElement *element = &layout.elements[0];
            CHECK(element->w.kind == FVL_PERCENT && element->w.value == 100,
                  "percent length");
            CHECK(element->has_border && !element->border, "border false is preserved");
        }
        const FvlStyle *style = fvl_find_style(&layout, "card");
        CHECK(style != NULL && style->bold && style->has_fg && !style->has_bg,
              "named style lookup and optional colour");
        fvl_layout_free(&layout);
    }
    fvl_error_free(&error);
}

static void test_parse_errors(void) {
    expect_error("sheet \"s\" 10 10;\nlet x = 1", 2, "expected ';'",
                 "missing semicolon reports line 2");
    expect_error("let x = 1;", 1, "sheet", "missing sheet is reported");
    {
        FvlLayout layout;
        FvlError error;
        bool ok = evaluate("sheet \"s\" 10 10;\nlet x = @;", &layout, &error);
        CHECK(!ok, "unexpected character rejected");
        CHECK(error.line == 2 && error.message != NULL &&
                  strstr(error.message, "unexpected character") != NULL,
              "unexpected character reports line and message");
        if (ok) fvl_layout_free(&layout);
        fvl_error_free(&error);
    }
    expect_error("sheet \"s\" 0 10;", 1, "must be positive",
                 "non-positive sheet size rejected");
    expect_error("sheet \"s\" 10 10;\nlet x = 9223372036854775808;",
                 2, "too large", "oversized literal is accepted only when in range");
}

static void test_runtime_errors(void) {
    expect_error("sheet \"s\" 10 10;\nlet x = missing;", 2,
                 "undefined variable", "undefined variable reports line 2");
    expect_error("sheet \"s\" 10 10;\nlet x = 1 / 0;", 2,
                 "division by zero", "division by zero reports line 2");
    expect_error("sheet \"s\" 10 10;\nif 1 { let x = 2; }", 2,
                 "boolean", "if requires a boolean");
    expect_error("sheet \"s\" 10 10;\ntone(\"x\", \"red\");", 2,
                 "invalid colour", "invalid colour is rejected");
    expect_error("sheet \"s\" 10 10;\nreturn 1;", 2,
                 "outside a function", "return outside a function");
    expect_error("sheet \"s\" 10 10;\nlet x = 1; let x = 2;", 2,
                 "already declared", "let cannot redeclare in the same scope");
    expect_error("sheet \"s\" 10 10;\nset x = 2;", 2,
                 "undefined variable", "set requires an existing binding");
    expect_error("sheet \"s\" 10 10;\nlet x = \"a\" - \"b\";", 2,
                 "expects two numbers", "operator type checking");
    expect_error("sheet \"s\" 10 10;\ncomponent(\"text\", \"x\", 0, 0, 2, 1, \"x\", \"missing\", \"\", \"\", \"vänster\", none, \"\", \"\");",
                 2, "unknown style", "unknown component style");
    expect_error("sheet \"s\" 10 10;\ncomponent(\"text\", \"x\", 0, 0, 2, 1, \"x\", \"\", \"\", \"\", \"vänster\", none, \"\", \"\");\ncomponent(\"text\", \"x\", 0, 1, 2, 1, \"x\", \"\", \"\", \"\", \"vänster\", none, \"\", \"\");",
                 3, "duplicate component id", "duplicate component id");
}

static void test_scope_recursion_and_depth(void) {
    const char *source =
        "sheet \"s\" 12 4;\n"
        "let a = 1;\n"
        "if true { let a = 2; if true { let a = 3; set a = 4; } }\n"
        "component(\"text\", \"scope\", 0, 0, 2, 1, str(a), \"\", \"\", \"\", \"vänster\", none, \"\", \"\");\n"
        "fn fib(n) { if n < 2 { return n; } return fib(n - 1) + fib(n - 2); }\n"
        "component(\"text\", \"fib\", 0, 1, 2, 1, str(fib(8)), \"\", \"\", \"\", \"vänster\", none, \"\", \"\");\n";
    FvlLayout layout;
    FvlError error;
    bool ok = evaluate(source, &layout, &error);
    CHECK(ok, "block scopes and recursion evaluate");
    if (ok) {
        CHECK(layout.element_count == 2, "scope and fib components");
        if (layout.element_count == 2) {
            CHECK(str_eq_cstr(layout.elements[0].label, "1"),
                  "inner let/set does not leak to outer scope");
            CHECK(str_eq_cstr(layout.elements[1].label, "21"), "recursive fib");
        }
        fvl_layout_free(&layout);
    }
    fvl_error_free(&error);
    expect_error("sheet \"s\" 10 10;\nfn f(n) { if n == 0 { return 0; } return f(n - 1); }\nlet x = f(250);",
                 2, "call depth limit", "recursion depth limit");
    expect_error("sheet \"s\" 10 10;\nfn f(n) { return f(n); }\nlet x = f(0);",
                 2, "call depth limit", "unbounded recursion is stopped");
}

static void test_syntax_and_types(void) {
    const char *source =
        "sheet \"s\" 20 8;\n"
        "let n = 7;\n"
        "let t = \"å\" + str(n);\n"
        "tone(\"ink\", \"#0a0B0c\");\n"
        "style(\"fg\", \"ink\", none, none, true);\n"
        "component(\"text\", \"t\", 0, 0, \"50%\", 2, t, \"fg\", \"\", \"\", \"mitten\", true, \"note\", \"★\");\n";
    FvlLayout layout;
    FvlError error;
    bool ok = evaluate(source, &layout, &error);
    CHECK(ok, "texts, style and all component fields evaluate");
    if (ok) {
        CHECK(layout.element_count == 1, "one fully specified component");
        if (layout.element_count == 1) {
            const FvlElement *element = &layout.elements[0];
            CHECK(str_eq_cstr(element->label, "å7"), "Unicode text and str()");
            CHECK(str_eq_cstr(element->align, "mitten"), "alignment is preserved");
            CHECK(element->has_border && element->border, "border true is preserved");
            CHECK(str_eq_cstr(element->note, "note") &&
                      str_eq_cstr(element->glyph, "★"),
                  "note and glyph are preserved");
        }
        fvl_layout_free(&layout);
    }
    fvl_error_free(&error);
    expect_error("sheet \"s\" 10 10;\ncomponent(\"text\", \"\", 0, 0, 2, 1, \"x\", \"\", \"\", \"\", \"vänster\", none, \"\", \"\");",
                 2, "must not be empty", "empty component id");
    expect_error("sheet \"s\" 10 10;\ntone(\"a\", \"#010203\"); style(\"x\", \"none\", none, none, false);",
                 2, "unknown tone", "style references must exist");
    expect_error("sheet \"s\" 10 10;\ncomponent(\"nope\", \"x\", 0, 0, 2, 1, \"x\", \"\", \"\", \"\", \"vänster\", none, \"\", \"\");",
                 2, "unknown component kind", "component kind whitelist");
}

int main(void) {
    common_init();
    test_imperative_sheet();
    test_conditionals_and_short_circuit();
    test_lengths_and_optional_attributes();
    test_parse_errors();
    test_runtime_errors();
    test_scope_recursion_and_depth();
    test_syntax_and_types();
    printf("FVL unit tests: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
