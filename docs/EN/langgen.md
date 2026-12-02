# `!langgen!` Language & DSL Creation Engine Specification (v5.0)

The `!langgen!` module enables rapid creation of domain-specific languages (DSLs), scripting environments, and custom compilers without writing manual lexers or recursive-descent parsers, allowing a complete interpreter in 15–30 lines of GrassGreen.

### Including the Module
```grass
!GrassGreen!
!langgen!
```

### Grammar & Rule Configuration

- `lang_new(name)` — Creates a language definition named `name` and returns its handle.
- `lang_comment(lang, prefix)` — Sets the single-line comment prefix (e.g. `"//"` or `"#"`), stripping comments while preserving line numbers.
- `lang_rule(lang, rule_name, pattern)` — Registers a syntax rule from `pattern`.

#### Supported Pattern Placeholders:
- `{id}` — Identifier (variable, function, or command name).
- `{num}` — Numeric literal (integer or floating-point).
- `{str}` — Quoted string literal (quotes stripped automatically).
- `{expr}` — Expression continuing up to the next rule delimiter (e.g. `;`).
- `{block}` — Brace-delimited nested code block `{ ... }` with automatic brace balancing.

### Parsing & AST Traversal

- `lang_parse(lang, source_code)` — Parses source code against registered rules, reporting line-numbered syntax errors if any, and returns a program handle.
- `lang_count(program)` — Returns the number of parsed instructions.
- `lang_cmd(program, index)` — Returns the matched `rule_name` at `index`.
- `lang_arg(program, index, arg_index)` — Returns the captured placeholder string at 0-based `arg_index`.

### Expression Evaluator & Environment Variables

- `lang_eval(lang, expr_str)` — Built-in fast evaluator supporting arithmetic (`+`, `-`, `*`, `/`, `%`), bitwise (`&`, `|`, `^`, `<<`, `>>`), and comparison (`==`, `!=`, `<`, `>`, `<=`, `>=`) operators, parentheses, and language variables.
- `lang_set_var(lang, name, val)` — Stores a variable in `lang`'s environment.
- `lang_get_var(lang, name)` — Retrieves a variable from `lang`'s environment.

### Example: A Working DSL in Under 30 Lines

```grass
!GrassGreen!
!langgen!

int main() {
    take lang = lang_new("SimpleDSL");
    lang_comment(lang, "//");
    lang_rule(lang, "var", "let {id} = {expr};");
    lang_rule(lang, "out", "print {expr};");
    lang_rule(lang, "loop", "repeat {num} times {block}");

    take code = "let a = 15;\nlet b = 5;\nprint a * b + 25;\nrepeat 3 times { print a; }";
    take prog = lang_parse(lang, code);
    take total = lang_count(prog);

    take i = 0;
    while (i < total) {
        take cmd = lang_cmd(prog, i);
        if (cmd == "var") {
            lang_set_var(lang, lang_arg(prog, i, 0), lang_eval(lang, lang_arg(prog, i, 1)));
        }
        if (cmd == "out") {
            gout << "[SimpleDSL]: " << lang_eval(lang, lang_arg(prog, i, 0)) << endl;
        }
        if (cmd == "loop") {
            take n = lang_eval(lang, lang_arg(prog, i, 0));
            take sub = lang_parse(lang, lang_arg(prog, i, 1));
            take k = 0;
            while (k < n) {
                take j = 0;
                while (j < lang_count(sub)) {
                    if (lang_cmd(sub, j) == "out") {
                        gout << "[SimpleDSL Loop]: " << lang_eval(lang, lang_arg(sub, j, 0)) << endl;
                    }
                    j = j + 1;
                }
                k = k + 1;
            }
        }
        i = i + 1;
    }
    return 0;
}
```
