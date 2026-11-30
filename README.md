<div align="center">

<img src="logo.svg" alt="GrassGreen Logo" width="112" />

# GrassGreen (G&G)

**Systems programming language with C++ syntax, a custom native x86-64 backend, deterministic RAII, and full bare-metal OS tooling — zero LLVM dependencies.**

[English](README.md) | [Русский](RU-README.md) | [Website](https://grassgreen.info) | [Architecture](ARCHITECTURE.md) | [Documentation](docs/library.md)

![Version](https://img.shields.io/badge/version-4.4.0-00b359?style=flat-square)
![Standard](https://img.shields.io/badge/core-C%2B%2B20-0d1117?style=flat-square&labelColor=161b22&color=00b359)
![Targets](https://img.shields.io/badge/targets-Windows%20%7C%20Linux%20%7C%20Bare--Metal-161b22?style=flat-square)
![Backend](https://img.shields.io/badge/backend-Native%20x86--64%20%2B%20VM%2FJIT-161b22?style=flat-square)
![License](https://img.shields.io/badge/license-MIT-00b359?style=flat-square)

<br />

<img src="https://readme-typing-svg.demolab.com?font=JetBrains+Mono&weight=600&size=16&duration=2800&pause=900&color=00FF88&background=0D1117&center=true&vCenter=true&width=760&height=52&lines=grg+--native+-O3+app.grass+-o+app.exe+%7C+Native+x86-64+PE32%2B%2FELF;grg+--kernel+--multiboot+os.grass+-o+os.bin+%7C+Bare-Metal+OS+Kernel;grg+--iso+os.grass+-o+os.iso+%7C+Bootable+El+Torito+ISO+Image;C%2B%2B+Syntax+%7C+Deterministic+RAII+%7C+Zero+LLVM+Dependencies" alt="GrassGreen CLI Demo" />

</div>

---

## Table of Contents

- [What is GrassGreen](#what-is-grassgreen)
- [Who It Is For and Why](#who-it-is-for-and-why)
- [What Is New in v4.4.0 and v4.3.0](#what-is-new-in-v440-and-v430)
- [Architecture Overview](#architecture-overview)
- [Quick Start](#quick-start)
- [Code Examples](#code-examples)
- [Installation and Building](#installation-and-building)
- [Compiler CLI Reference (`grg`)](#compiler-cli-reference-grg)
- [Package Manager (`gpm`) and C/C++ Embedding](#package-manager-gpm-and-cc-embedding)
- [Standard Library Catalog](#standard-library-catalog)
- [IDE Support (Visual Studio and VS Code)](#ide-support-visual-studio-and-vs-code)
- [Documentation Index](#documentation-index)
- [License](#license)

---

## What is GrassGreen

**GrassGreen (G&G)** is a compiled, general-purpose and systems-level programming language written from scratch in C++20. It combines familiar C++-style syntax with a complete, self-contained compilation toolchain (`grg` / `grassc`) that requires no LLVM, no external assemblers (NASM/GAS), and no third-party linkers.

From a single `.grass` source file, GrassGreen can target three execution models:

1. **Native Machine Code (`--native`):** Compiles through its own SSA intermediate representation (`GrassIR`), optimization passes, linear-scan register allocator, and x86-64 encoder directly into standalone PE32+ (`.exe`), ELF64, COFF (`.obj`), or flat binary (`.bin`) executables.
2. **High-Speed VM and x86-64 JIT (`grg` / `--jit`):** Executes bytecode using computed-goto dispatch, 64-bit NaN-boxing, an arena allocator, and an x86-64 SSE2 JIT compiler for hot loops.
3. **Bare-Metal and OS Development (`--kernel`, `--multiboot`, `--iso`, `--sys`):** Compiles freestanding code with built-in inline x86-64 assembly, MMIO/Port I/O, PS/2 keyboard drivers, and direct El Torito bootable `.iso` generation ready for QEMU, VirtualBox, or real hardware.

---

## Who It Is For and Why

| Audience | What GrassGreen Solves |
| --- | --- |
| **Systems and OS Developers** | Eliminates complex cross-compiler toolchains, linker scripts, NASM stubs, and `grub-mkrescue`. Write an OS kernel, drivers, and a bootable `.iso` in one language with one command. |
| **Desktop and Tooling Builders** | Ships with a built-in vector GUI engine (`VD+`), native audio synthesis, 2D/3D graphics, XPBD physics, networking, JSON, SQL-free embedded DB (`GSE`), and binary file I/O out of the box. |
| **Compiler and DSL Authors** | Self-hosting ready: binary I/O, bitwise packing, universal C FFI (`!ffi!`), CLI arguments, and a declarative DSL generator (`!langgen!`) built into the standard library. |
| **C/C++ Developers Exploring Clean Internals** | Modular C++20 codebase (`ARCHITECTURE.md`) with transparent AST, SSA IR, x86-64 encoder, and PE/ELF writers — easy to read, audit, embed via `libgrassvm`, and extend. |

---

## What Is New in v4.4.0 and v4.3.0

### Version 4.4.0 — Full OOP, Typed Pointers, Deterministic RAII and Modular Core
- **Full Object-Oriented Programming (`class`, `struct`, `enum`):** Native and VM support for classes and C-ABI structs, single inheritance, virtual methods with vtables, `override`, constructors, destructors, `this`, and dynamic allocation (`new` / `delete`).
- **Dual-Mode Memory Model and Deterministic RAII:**
  - *Automatic RAII Mode:* Scope-based resource tracking and automatic destructor/buffer cleanup on normal exit and early `return`, with zero garbage collection pauses.
  - *Direct System Mode:* Manual heap and bare-metal control (`alloc`, `free`, `realloc`, raw pointers, MMIO).
- **Audited Typed Pointers and Security Hardening:** Full support for `T*`, `&`, `*`, scaled pointer arithmetic (`ptr + i`, `ptr[i]`, `p2 - p1`), `p->field`, `p->method()`, and `nullptr` across both GrassVM and the `--native` Win64/ELF64 backend (17 compiler and ABI defects resolved — see [BUGS.md](BUGS.md)).
- **Modular Compiler Architecture:** Monolithic compiler sources decomposed into focused subsystems under `src/cli/`, `src/frontend/`, `src/native/`, `src/vm/`, `src/baremetal/`, `src/runtime/`, and `src/media/` (see [ARCHITECTURE.md](ARCHITECTURE.md)).
- **IDE Tooling Upgrade (`v4.4.0`):** Updated VS Code extension (`grassgreen-4.4.0.vsix`) and Visual Studio 2022/2026 extension (`GrassGreen-VS`) with full OOP syntax highlighting, smart brace completion, workspace symbol indexing, real-time error list diagnostics, and module-aware IntelliSense.

### Version 4.3.0 — Self-Hosting Core, Bare-Metal TUI/VFS and FFI
- **Self-Hosting Primitives:** Binary I/O (`fs_read_bytes`, `fs_write_bytes`), CLI arguments (`cli_args()`), native bitwise operators (`&`, `|`, `^`, `~`, `<<`, `>>`), little-endian packers (`pack_u16`, `pack_u32`, `pack_u64`), global `take` declarations, and explicit `void` / `void*`.
- **Universal C FFI (`!ffi!`):** Dynamic loading of native shared libraries (`LoadLibraryA` / `dlopen`), symbol lookup (`ffi_sym`), and direct C function calls (`ffi_call`).
- **Language & DSL Engine (`!langgen!`):** Define custom languages and interpreters in 15–20 lines using rule templates (`{id}`, `{num}`, `{str}`, `{expr}`, `{block}`).
- **Bare-Metal Environment (`!baremetal!`):** 16 VGA colors + HEX RGB matching, `not_clear` screen protection, decoded `read_key()`, TUI widgets (`draw_box`, `menu`, `progress_bar`), ACPI `reboot()` / `poweroff()`, and declarative/host-packed RamFS (`virtual_struct` / `physical_struct`).
- **3D Graphics and XPBD Physics (`!gfx3d!`, `!math3d!`, `!physics!`):** Portable software 3D rasterizer with Z-buffer, `.obj` loading, dynamic lighting, direct framebuffer binding, and real-time XPBD rigid-body and cloth physics.

---

## Architecture Overview

```text
  [.grass source]
         |
         v
  Lexer & Parser  --->  Semantic Analyzer (GrassSema: types, modules, RAII, OOP)
         |
         +----------------------------------------+
         |                                        |
         v                                        v
  GrassIR (SSA IR)                         Bytecode Compiler
   - Mem2Reg & Dominators                   - Constant folding & opcode fusion
   - LICM, Inlining, Loop Unrolling         - Computed-goto Dispatch VM
   - SSE2 / AVX2 Vectorization              - 64-bit NaN-boxing & Arena Allocator
   - Linear-Scan Register Allocation        - Native x86-64 SSE2 JIT (--jit)
         |                                        |
         v                                        v
  Native x86-64 / x86 Encoder              Standalone Packer (-emit-exe)
   - Win64 PE32+ (.exe) / COFF (.obj)       - Embedded bytecode executable
   - Linux ELF64 (.o / binary)              - Embeddable libgrassvm C API
   - Bare-Metal (.bin / .sys / .iso)
```

For the full file-by-file module map, see [ARCHITECTURE.md](ARCHITECTURE.md).

---

## Quick Start

Create `hello.grass`:

```cpp
!GrassGreen!

class Greeter {
    string name;

    void greet() {
        gout << "Hello from GrassGreen 4.4.0, " << this.name << "!" << endl;
    }
}

int main() {
    Greeter g;
    g.name = "Systems Developer";
    g.greet();
    return 0;
}
```

Run immediately in the VM:
```bash
grg hello.grass
```

Compile directly to a native x86-64 executable (no VM):
```bash
grg --native -O3 hello.grass -o hello.exe
```

Package into a standalone VM executable:
```bash
grg -O3 -emit-exe hello.grass -o hello.exe
```

---

## Code Examples

### 1. Typed Pointers, OOP and Cryptography (`!CoreMath!`)

```cpp
!GrassGreen!
!CoreMath!

struct Player {
    take name;
    int hp;

    void damage(int amount) {
        this.hp -= amount;
        if (this.hp < 0) {
            this.hp = 0;
        }
    }
}

int main() {
    Player hero;
    hero.name = "Knight";
    hero.hp = 100;

    int* hp_ptr = &hero.hp;
    *hp_ptr = 120;
    hero.damage(35);

    gout << hero.name << " HP: " << hero.hp << endl;
    gout << "SHA-256: " << sha256("GrassGreen-4.4.0") << endl;
    return 0;
}
```

### 2. Bare-Metal OS Kernel with Inline Assembly and Bootable ISO

```cpp
!GrassGreen!
!asm!
!keyboard!
!baremetal!

int main() {
    cli();
    color("#00FF88");
    gout << "GrassGreen Bare-Metal Kernel v4.4.0" << endl;
    gout << "Enter user name: ";

    take user = kbd_read_line();
    gout << "Welcome to GrassOS, " << user << "!" << endl;

    asm {
        sti
        hlt
    }
    return 0;
}
```

Build and boot in QEMU with a single command:
```bash
# Multiboot binary kernel
grg --kernel --multiboot kernel.grass -o kernel.bin
qemu-system-x86_64 -kernel kernel.bin -serial stdio

# Standalone bootable ISO image (El Torito No-Emulation)
grg --iso kernel.grass -o os.iso
qemu-system-x86_64 -cdrom os.iso
```

### 3. Vector Desktop GUI (`!interface!` — VD+ Engine)

```cpp
!GrassGreen!
!interface!

int main() {
    window {
        auto_size_display();
        border-radius-app(16);
        header("emerald");
        title("GrassGreen VD+ Studio");
        size(720, 480);
        theme("dark");
        clock();

        tab = "Home" {
            label "GrassGreen VD+ Vector Interface" {
                window-ob(50, 40);
                size(620, 36);
                middle();
                text-color("#00ff88");
            }

            button "Open Settings ->" {
                window-ob(200, 160);
                size(320, 48);
                middle();
                switch("Settings");
            }
        }

        tab = "Settings" {
            label "Application Settings" {
                window-ob(50, 40);
                size(620, 36);
                middle();
            }

            button "<- Back" {
                window-ob(200, 160);
                size(320, 48);
                middle();
                switch("Home");
            }
        }
    }
    return 0;
}
```

### 4. OS Multithreading (`!thread!`)

```cpp
!GrassGreen!
!thread!

take compute_sum(take n) {
    take total = 0;
    for (take i = 1; i <= n; i++) {
        total = total + i;
    }
    return total;
}

int main() {
    take worker = thread(compute_sum, 1000000);
    take result = thread_join(worker);
    gout << "Threaded sum: " << result << endl;
    return 0;
}
```

---

## Installation and Building

### Option 1: Windows Installer (`setup.exe`)
1. Run `setup.exe` from the repository root (or from [GitHub Releases](https://github.com/m1oky/GrassGreen/releases)).
2. Choose the target directory (default: `C:\GrassGreen`) and click **Install**.
3. The installer deploys `grg.exe`, `grassc.exe`, `gpm.exe`, registers `.grass` / `.gdb` file icons and associations, and updates `PATH`.

Silent installation:
```cmd
setup.exe /silent
```

### Option 2: Universal Linux Installer (`install.sh`)
Supports Arch Linux / Manjaro (`pacman`), Ubuntu / Debian (`apt`), Fedora (`dnf`), openSUSE (`zypper`), Alpine (`apk`), and Void (`xbps`):
```bash
chmod +x install.sh
./install.sh
```

### Option 3: Build from Source

Requires a C++20 compiler (MSVC, MinGW-w64 GCC, or Linux GCC).

**Windows:**
```cmd
build.bat
```
*(Uses parallel compilation via `tools/fast_build.py` when Python is available, otherwise falls back to MSVC `/MP` or `g++`.)*

**Linux:**
```bash
chmod +x build.sh
./build.sh
```
Produces `bin/grassc`, `bin/grg`, `bin/gpm`, and `bin/libgrassvm.so`.

---

## Compiler CLI Reference (`grg`)

Invoke the compiler via `grg [options] <file.grass>` (alias: `grassc`).

| Category | Flag | Description |
| --- | --- | --- |
| **Execution & VM** | `grg <file.grass>` | Compile and run immediately in GrassVM |
| | `-r`, `--run`, `./!` | Explicitly compile and run in GrassVM |
| | `-o <file>` | Specify output file path |
| | `-c` | Emit pure bytecode (`.grassc`) without executable wrapper |
| | `-emit-exe` | Package bytecode into a standalone executable (PE / ELF) |
| | `--jit` | Force native x86-64 JIT compilation for hot loops |
| | `-O0`, `-O1`, `-O2`, `-O3` | Optimization level (default: `-O2`; `-O3` enables auto-JIT) |
| **Native Backend** | `--native` | Compile directly to native standalone x86-64 machine code (no VM) |
| | `--emit-ir` | Dump textual SSA `GrassIR` before and after optimization passes |
| | `--emit-obj <path>` | Emit COFF (`.obj`) or ELF (`.o`) object file |
| | `--emit-bin <path>` | Emit flat bare-metal binary image (`.bin`) |
| | `--arch <x64\|x32>` | Target CPU architecture (default: `x64`) |
| | `--abi <mode>` | Calling convention: `win64`, `sysv64`, `cdecl32`, `baremetal64`, `baremetal32` |
| | `--base-addr <hex>` | Kernel load base address (default: `0x100000`) |
| **Bare-Metal & OS** | `--freestanding` | Freestanding kernel build without libc / C++ runtime |
| | `--multiboot` | Emit Multiboot 1/2 header and Protected Mode stub (GRUB / QEMU) |
| | `--kernel` | Compile into a raw binary OS kernel (`.bin`) |
| | `--sys` | Compile device drivers and kernel modules (`.sys`) |
| | `--iso` | Generate a bootable El Torito No-Emulation `.iso` image |
| **Diagnostics** | `--check` | Run syntax and semantic analysis only (no codegen) |
| | `--no-sema` | Disable static semantic analysis before codegen |
| | `--dump-ast` | Print AST and C-ABI struct layouts |
| | `-S` | Print human-readable bytecode disassembly |
| | `--time` | Measure compilation time per stage in milliseconds |
| **General** | `--en` / `--ru` | Switch compiler diagnostic language (English / Russian) |
| | `-V`, `--version` | Show compiler version information |
| | `-h`, `--help` | Show CLI help |

---

## Package Manager (`gpm`) and C/C++ Embedding

### Grass Package Manager (`gpm`)
Manage multi-file projects (`import "module.grass";`) and dependencies via `grass.cfg`:

```bash
gpm init my_app        # Create project skeleton (grass.cfg, src/main.grass, libs/, build/)
gpm install my_lib     # Install package into libs/ and register in grass.cfg
gpm build              # Compile project according to grass.cfg
gpm run                # Build and execute project
gpm create my_lib      # Scaffold a publishable GrassGreen library
```

### Embedding GrassVM in C/C++ (`libgrassvm`)
Link against `grassvm.lib` / `grassvm.dll` (Windows) or `libgrassvm.so` (Linux) using `include/grassvm.h`:

```cpp
#include "grassvm.h"

int main() {
    GrgVM* vm = grg_vm_create();
    grg_vm_set_int(vm, "scale", 42);
    grg_vm_eval(vm, "!GrassGreen!\nint main() { gout << scale << endl; return 0; }");
    grg_vm_destroy(vm);
    return 0;
}
```

Full API reference: [docs/embedding.md](docs/embedding.md) and [docs/gpm.md](docs/gpm.md).

---

## Standard Library Catalog

Modules are imported at the top of a `.grass` file using `!ModuleName!`.

| # | Directive | Domain | Capabilities |
| --- | --- | --- | --- |
| 1 | `!GrassGreen!` | Core | Control flow, `gout`/`gin`, strings, dynamic arrays, OOP, base types |
| 2 | `!memory!` | Core | Heap/Arena allocator, bitwise packers (`pack_u16`/`u32`/`u64`), RAM stats |
| 3 | `!time!` | Core | High-resolution system clock, profiling (`start_time`/`stop_time`) |
| 4 | `!random!` | Core | PRNG integers, floats, and random strings |
| 5 | `!FastMath!` | Math | Fast trigonometry, roots, `lerp`, rounding |
| 6 | `!CoreMath!` | Math | High-precision math, SHA-256, `pow_mod`, `gcd`, quantum gate simulator |
| 7 | `!math3d!` | Math | 3D linear algebra: `vec3` and `mat4` transforms (Win/Linux/Bare-Metal) |
| 8 | `!interface!` | Media | VD+ vector desktop GUI: rounded windows, tabs, themes, DPI scaling, clock |
| 9 | `!audio!` | Media | Native waveform synthesis (Sine, Square, Sawtooth, Triangle, Noise) & WAV |
| 10 | `!2DGraphics!` | Media | 2D canvas, double buffering, primitives, sprites, keyboard polling |
| 11 | `!gfx3d!` | Media | 3D software rasterizer, Z-buffer, `.obj` loader, lighting, raw framebuffer |
| 12 | `!physics!` | Media | Real-time XPBD physics: rigid bodies, destructible materials, cloth, raycast |
| 13 | `!fsys!` | System | Filesystem API and raw binary I/O (`fs_read_bytes`, `fs_write_bytes`) |
| 14 | `!sys!` | System | OS diagnostics, `cli_args()`, clipboard, display and CPU telemetry |
| 15 | `!proc!` | System | Process enumeration, PID lookup, memory inspection, termination |
| 16 | `!thread!` | System | OS threads (`thread`, `async`), join/detach, native mutexes |
| 17 | `!ffi!` | System | Universal C FFI: `ffi_open`, `ffi_sym`, `ffi_call`, `ffi_close` |
| 18 | `!langgen!` | Metaprog | Declarative DSL and custom language generator with rule templates |
| 19 | `!database!` | Data | Embedded GSE Key-Value database (`.gdb`, tables, encryption) |
| 20 | `!json!` | Data | JSON parser, builder, validator, and minifier |
| 21 | `!GrassNet!` | Network | TCP/IP sockets, HTTP/HTTPS requests, DNS lookup, ping, socket server |
| 22 | `!GrassWeb!` | Network | Declarative web frontend and landing page engine |
| 23 | `!tg!` | Network | Telegram Bot API integration (messages, photos, documents) |
| 24 | `!mmio!` | Low-Level | Physical MMIO read/write, x86 Port I/O, memory barriers, `volatile` |
| 25 | `!asm!` | Low-Level | Built-in x86/x86-64 inline assembler (`CR0`–`CR4`, `cli`/`sti`/`hlt`, ports) |
| 26 | `!keyboard!` | Low-Level | PS/2 keyboard controller (`0x60`/`0x64`), scan codes, line input |
| 27 | `!hardware!` | Low-Level | Direct hardware telemetry: CPUID, cores, caches, RAM, BIOS, PCI bus |
| 28 | `!baremetal!` | Low-Level | Bare-metal VGA/HEX colors, `not_clear`, TUI widgets, ACPI power, RamFS/VFS |

---

## IDE Support (Visual Studio and VS Code)

### Visual Studio Code (`grassgreen-4.4.0.vsix`)
Located in `.vscode/extension/` and `bin/`:
- Full TextMate syntax highlighting for all keywords, OOP constructs (`class`, `struct`, `enum`, `new`, `delete`), module directives, inline assembly, and VD+ GUI DSL.
- Custom file icons for `.grass` and `.gdb`.
- Built-in IntelliSense, snippets, and hotkeys: `F5` (compile & run), `Ctrl+Shift+B` (build `.exe`), and Multiboot kernel build command.

Install via CLI:
```bash
code --install-extension .vscode/extension/grassgreen-4.4.0.vsix
```

### Visual Studio 2022 / 2026 (`GrassGreen-VS`)
Native MEF/VSIX extension in `GrassGreen-VS/`:
- Multi-color syntax classification and real-time parser diagnostics (red squiggles & Error List integration).
- Smart brace completion, workspace symbol indexing, and module-scoped IntelliSense (including struct/class member completion after `.`).
- Direct build and execution hotkeys (`F5`, `Ctrl+F5`, `Ctrl+Shift+B`).

---

## Documentation Index

All detailed module references reside in `docs/`:

- **Core & Tooling:** [`main.md`](docs/main.md) · [`library.md`](docs/library.md) · [`gpm.md`](docs/gpm.md) · [`embedding.md`](docs/embedding.md) · [`languages.md`](docs/languages.md) · [`ARCHITECTURE.md`](ARCHITECTURE.md) · [`BUGS.md`](BUGS.md)
- **Systems & Metaprogramming:** [`ffi.md`](docs/ffi.md) · [`langgen.md`](docs/langgen.md) · [`memory.md`](docs/memory.md) · [`thread.md`](docs/thread.md) · [`fsys.md`](docs/fsys.md) · [`sys.md`](docs/sys.md) · [`proc.md`](docs/proc.md) · [`time.md`](docs/time.md)
- **Bare-Metal & OS Dev:** [`baremetal.md`](docs/baremetal.md) · [`asm.md`](docs/asm.md) · [`mmio.md`](docs/mmio.md) · [`keyboard.md`](docs/keyboard.md) · [`hardware.md`](docs/hardware.md)
- **Graphics, Audio & Physics:** [`interface.md`](docs/interface.md) · [`audio.md`](docs/audio.md) · [`2DGraphics.md`](docs/2DGraphics.md) · [`gfx3d.md`](docs/gfx3d.md) · [`math3d.md`](docs/math3d.md) · [`physics.md`](docs/physics.md)
- **Math, Data & Web:** [`fastmath.md`](docs/fastmath.md) · [`coremath.md`](docs/coremath.md) · [`random.md`](docs/random.md) · [`gdb.md`](docs/gdb.md) · [`json.md`](docs/json.md) · [`GrassNet.md`](docs/GrassNet.md) · [`WEB.md`](docs/WEB.md) · [`tg.md`](docs/tg.md)

---

## License

GrassGreen is distributed under the [MIT License](LICENSE).