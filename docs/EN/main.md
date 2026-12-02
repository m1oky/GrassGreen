# `!GrassGreen!` Core Language Specification (v5.0)

### Control Flow & Core Syntax
- `int main() { ... }` — Main program entry point, ending with `return 0;`.
- `void name(arg1, arg2) { ... }` — Procedures and functions with no return value (`void`). Untyped `void*` and typed `ptr<T>` pointers are supported.
- `take name = value;` — Variable declaration. Supported both inside functions (local scope) and at top level (global variables initialized before `main()` and accessible across all functions).
- `u8`, `u16`, `u32`, `u64`, `i8`, `i16`, `i32`, `i64`, `usize`, `ptr<T>` — Fixed-width systems integer types and typed pointers (v5.0). See [system_stack.md](system_stack.md).
- `extern "C"` / `export "C"` — Direct C-ABI symbol import and export (including variadic `...` functions and external linker globals).
- `use utf - <id>;` — Configures terminal encoding, code page, and keyboard layout (`use utf - 8;`, `use utf - 2;`, `use utf - 1251;`, `use utf - ru;`). Full specification: [languages.md](languages.md).
- `take name(arg1, arg2) { ... }` — User-defined function with dynamic return value.
- `return value;` / `return;` — Returns from a function with a value (or empty `return;` for `void`).
- `if (cond) { ... } else { ... }` — Conditional branching.
- `while (cond) { ... }` — Pre-checked loop.
- `for (take i = 0; i < N; i++) { ... }` — Counter-based loop.
- `break;` — Exits the innermost loop immediately.
- `continue;` — Jumps to the next loop iteration.
- `struct Name { ... }` / `packed struct Name { ... }` — Composite data types (standard C-ABI alignment or 1-byte packed layout with zero padding in `packed struct`), with method support.
- `take arr = []; arr.push(val); arr.pop();` — Dynamic array initialization and mutation methods.
- `import "module.grass";` — Imports an external module with `#pragma once` semantics.

### Structs & Methods (Lightweight OOP)
GrassGreen supports object-oriented programming built on `struct`, allowing typed data fields alongside member methods.

#### 1. Method Declaration Syntax
Methods are declared using `take`, `void`, or explicit types (`int`, `string`, etc.):

```grass
struct Player {
    int hp;
    int max_hp;
    string name;

    take init(n, h) {
        this.name = n;
        this.hp = h;
        this.max_hp = h;
    }

    take take_damage(dmg) {
        this.hp = this.hp - dmg;
        if (this.hp < 0) {
            this.hp = 0;
        }
    }

    take is_alive() {
        return this.hp > 0;
    }

    take heal(amount) {
        this.hp = this.hp + amount;
        if (this.hp > this.max_hp) {
            this.hp = this.max_hp;
        }
    }
}
```

#### 2. The `this` Keyword
Inside any struct method, `this` refers to the current struct instance:
- `this.field` — reads a field of the current instance.
- `this.field = value` — writes a field of the current instance.
- `this.field += val`, `this.field -= val` — compound field assignments.
- `this.other_method()` — calls another method on the same instance.

#### 3. Parser Desugaring (Zero-Cost Abstraction)
1. A struct method `struct StructName { take method(a, b) { ... } }` lowers to `StructName_method(this, a, b)` with an implicit `this` parameter.
2. `instance.method(x, y)` desugars directly to `StructName_method(instance, x, y)`.
3. Full C-ABI binary compatibility is preserved: instances store data fields only, with zero vtable overhead.

#### 4. Example

```grass
!GrassGreen!

struct Point {
    int x;
    int y;

    take set_pos(new_x, new_y) {
        this.x = new_x;
        this.y = new_y;
    }

    take dist_sq() {
        return this.x * this.x + this.y * this.y;
    }
}

int main() {
    take pt = Point();
    pt.set_pos(3, 4);
    take d = pt.dist_sq();
    gout << "Distance squared: " << d << endl;
    return 0;
}
```

### Bitwise & Arithmetic Operators
- `&` — Bitwise AND.
- `|` — Bitwise OR.
- `^` — Bitwise XOR.
- `~` — Bitwise NOT.
- `<<` — Left shift (SHL).
- `>>` — Right shift (SHR).
- `+`, `-`, `*`, `/`, `%` — Standard arithmetic operators.

### Streaming I/O Pipeline
- `gout << val1 << val2 << endl;` — Streaming console output (via direct OS syscalls: Win32 `WriteFile` / Linux `write`).
- `gin >> variable;` — Streaming console input (with hardware PS/2 support on bare metal).
- `endl` — Flushes output and writes a newline (`\n`).
- `text;` — Quick empty separator line output.
- `/n;` — Forces a console newline.
- `input(prompt, target_var)` — Prints a prompt and reads whitespace-delimited input.
- `input.getline(prompt, target_var)` — Reads an entire line including spaces up to Enter.

### String API
- `len(str)` — Returns string length or array element count.
- `upper(str)` — Converts a string to uppercase.
- `lower(str)` — Converts a string to lowercase.
- `substr(str, start, length)` — Extracts a substring of `length` starting at `start`.
- `replace(str, search, replacement)` — Replaces all occurrences of `search` with `replacement`.
- `contains(str, substr)` — Checks substring presence (`1` if found, `0` otherwise).
- `trim(str)` — Strips leading and trailing whitespace and newlines.
- `to_str(number)` — Converts a number to a string.
- `to_num(str)` — Parses a string into a floating-point number.
- `typeof(var)` — Returns the runtime type name (`"string"`, `"number"`, `"struct"`, `"array"`).

### OS & Console Utilities
- `clear()` / `cls()` — Clears the terminal screen.
- `color(name)` — Sets console text color (`"green"`, `"cyan"`, `"red"`, `"yellow"`, `"white"`, `"blue"`, `"gray"`).
- `time()` — Current UNIX timestamp in seconds.
- `clock_ms()` — Monotonic hardware timer in milliseconds.
- `beep(freq, dur)` — Plays a system tone of specified frequency and duration.
- `msgbox(title, text)` — Displays a standard Windows modal `MessageBox`.
- `system(command)` — Executes an operating system shell command.
- `exists(filepath)` — Checks whether a file exists (`1` or `0`).
- `remove(filepath)` — Deletes a file from disk (returns `1` on success).

### Core Math
- `pow(base, exp)` — Raises `base` to `exp`.
- `floor(val)` — Rounds down to the nearest integer.
- `ceil(val)` — Rounds up to the nearest integer.
- `clamp(val, min_val, max_val)` — Clamps `val` to `[min_val, max_val]`.
- `abs(val)` — Absolute value.
- `sqrt(val)` — Square root of a non-negative number.

### Specialized Modules & v5.0 Documentation
- `!display!` — High-speed graphics output & screen capture (SIMD/SSE2, DXGI/MIT-SHM, LFB): [display.md](display.md).
- v5.0 Systems Stack (`extern "C"`, `export "C"`, `packed struct`, `ptr<T>`, `usize`, CPU/I/O intrinsics): [system_stack.md](system_stack.md).
- `!baremetal!` — Bare-metal kernel environment, Multiboot2 LFB, and page allocator: [baremetal.md](baremetal.md).
- `!ffi!` — Universal native C library FFI: [ffi.md](ffi.md).
- `!langgen!` — Domain-specific language (DSL) engine: [langgen.md](langgen.md).
- `!fsys!` — Filesystem and binary byte streams (`fs_read_bytes`, `fs_write_bytes`): [fsys.md](fsys.md).
- `!sys!` — OS info and CLI arguments (`cli_args`): [sys.md](sys.md).
- `!memory!` — Memory management and endian packing (`pack_u16`, `pack_u32`, `pack_u64`): [memory.md](memory.md).
