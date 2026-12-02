[English](README.md) | [Русский](README_RU.md) · Documentation: [docs/EN/](docs/EN/library.md) | [docs/RU/](docs/RU/library.md)

# GrassGreen (G&G) — Version 5.0

GrassGreen is a compiled systems-level programming language with C++-inspired syntax. The toolchain (`grg` / `grassc`) supports fast bytecode execution in GrassVM (`-r`) with an x86-64 JIT compiler, standalone `.exe` / Linux ELF64 native compilation (`--native`), COFF/ELF object emission (`--emit-obj`) for hybrid C/C++/NASM kernels, bare-metal OS image generation (`--freestanding`, `--kernel`, `--multiboot`, `--iso`, `--sys`), the high-speed `!display!` pixel engine, and the reactive vector GUI stack (`!vd!`, `!vd+!`, `!vd++!` / `!interface!`).

Official Website: [grassgreen.info](https://grassgreen.info)  
Repository: [github.com/m1oky/GrassGreen](https://github.com/m1oky/GrassGreen)

---

## What's New in GrassGreen v5.0 (Systems, Native ABI & High-Speed Display Edition)

- **1. Low-Level Systems Stack ([docs/EN/system_stack.md](docs/EN/system_stack.md)):**
  - **Direct C/C++/NASM Interop:** `extern "C"` (including variadic `...` functions and external global linker symbols) and `export "C"` unmangled symbols across Microsoft x64 (`win64`) and System V AMD64 (`sysv64`).
  - **Exact Binary Memory Layout:** `packed struct` (1-byte alignment, zero padding), fixed-width integer types (`u8`, `u16`, `u32`, `u64`, `i8`, `i16`, `i32`, `i64`, `usize`), typed pointers `ptr<T>` (casts, dereference, indexing, pointer arithmetic), and `volatile`.
  - **Native COFF & ELF Object Emission:** `--native --freestanding --emit-obj` produces `.obj` (COFF Win64) and `.o` (ELF SysV64) modules ready to link into hybrid C + GrassGreen kernels (such as **RWQos**).
  - **Overridable `weak` Kernel Hooks:** Built-in weak defaults for `alloc_page()` / `free_page(addr)` (4 KB aligned pages), `grass_alloc` / `grass_free` heap hooks, and `grass_multiboot_info` can be overridden cleanly by strong C definitions at link time.
- **2. Full x86-64 Bare-Metal Intrinsics & Multiboot2 LFB ([docs/EN/baremetal.md](docs/EN/baremetal.md)):**
  - **CPU & Port I/O Intrinsics (`!baremetal!` / `!asm!`):** `inb`/`outb`, `inw`/`outw`, `ind`/`outd`, `io_wait()`, `cli()`, `sti()`, `hlt()`, `nop()`, `pause()`, `read_cr0`/`write_cr0` through `CR4`, `lgdt`, `lidt`, `ltr`, `invlpg`, `rdtsc()`, `cpuid(leaf, subleaf, out_ptr)`, and inline `asm { ... }`.
  - **Multiboot 1 / Multiboot 2 Framebuffer:** Automatic Multiboot2 header with a `1024x768x32` Linear Framebuffer tag and kernel accessors `mb_fb_addr()`, `mb_fb_width()`, `mb_fb_height()`, `mb_fb_pitch()`, `mb_fb_bpp()`, `mb_mem_kb()`.
- **3. High-Speed `!display!` Graphics & Screen Capture Library ([docs/EN/display.md](docs/EN/display.md)):**
  - Unified `display.*` namespace working identically across `--native`, `-r` (VM), and `--freestanding` (OS kernels).
  - Scanline SIMD/SSE2 pixel pipelines, zero per-frame allocations, and `dirty_bits` row tracking.
  - **Freestanding LFB Mode:** `display.attach(lfb_addr, backbuf_addr, w, h, pitch)` with 128-bit `_mm_stream_si128` + `_mm_sfence()` streaming flushes and strictly forbidden MMIO reads (`get_pixel` reads from RAM backbuffer only).
  - **Desktop Backends:** DXGI Desktop Duplication + cached Win32 GDI `BitBlt` on Windows; dynamic `dlopen` X11 MIT-SHM + `/dev/fb0` fallback on Linux.
  - Built-in 8×8 bitmap font (`display.text`) supporting UTF-8 ASCII and full Cyrillic.
- **4. Reactive Graphical Stack (`!vd!`, `!vd+!`, `!vd++!` / `!interface!`):**
  - Vector GUI composition with `auto_size_display()`, `border-radius-app(r)`, `blur` / `backdrop_blur`, `header(...)` styles, reactive `tab` navigation, non-blocking `every(ms)` timers, `on_click`/`on_change` handlers, and integrated `!audio!` synthesis.
- **5. Self-Hosting & Ecosystem:**
  - Native SSA `GrassIR` backend (`--native`), computed-goto NaN-boxing VM (`-r`), x86-64 JIT (`--jit`), `!ffi!`, `!langgen!`, `!2DGraphics!`, `!gfx3d!`, `!physics!`, `gpm` package manager, `libgrassvm` C-API, and IDE extensions for VS Code and Visual Studio.

---

## Building the Compiler

### Windows (Parallel Python Build or `build.bat`)

Requires a C++20 compiler (`g++` MinGW-w64 or MSVC `cl.exe`) and Python 3 (optional, used by `build.bat` for parallel compilation):

```cmd
:: Recommended: runs tools/fast_build.py when Python is available, or falls back to cl.exe / g++
build.bat

:: Or run the parallel builder directly
python tools/fast_build.py
```

This builds `bin\grassc.exe`, `bin\grg.exe`, `bin\gpm.exe`, and `bin\grassvm.dll` / `bin\grassvm.lib`.

### Linux (`build.sh` or `install.sh`)

```bash
# Local build into bin/
chmod +x build.sh
./build.sh

# Full system installation (Arch, Ubuntu, Debian, Fedora, etc.)
chmod +x install.sh
./install.sh
```

---

## Quick Start & Execution Modes

Create `hello.grass`:

```grass
!GrassGreen!

int main() {
    gout << "Hello from GrassGreen v5.0!" << endl;
    return 0;
}
```

### 1. Run in GrassVM (`-r`)
```bash
grg -r hello.grass
```

### 2. Compile to Native Executable (`--native`)
```bash
# Windows PE32+ (.exe) or Linux ELF64
grg --native hello.grass -o hello.exe -r
grg --native --target=linux hello.grass -o hello
```

### 3. Build Standalone Freestanding Kernel & Bootable ISO (`--freestanding`, `--kernel`, `--iso`)
```bash
# Raw Multiboot 1/2 kernel binary (.bin)
grg --kernel --multiboot kernel.grass -o kernel.bin
qemu-system-x86_64 -kernel kernel.bin -serial stdio

# Bootable ISO image (El Torito No-Emulation)
grg --iso kernel.grass -o os.iso
qemu-system-x86_64 -cdrom os.iso
```

### 4. Hybrid C + GrassGreen Kernel Object (`--freestanding --emit-obj`)
```bash
# COFF Win64 (.obj) or ELF SysV64 (.o)
grg --native --freestanding --abi win64 --emit-obj kernel_mod.obj kernel_mod.grass
grg --native --freestanding --abi sysv64 --emit-obj kernel_mod.o kernel_mod.grass
```

---

## Standard Library Highlights

| Directive | Purpose | Documentation |
| :--- | :--- | :--- |
| `!GrassGreen!` | Core language, `u8`–`u64`/`i8`–`i64`/`usize`/`ptr<T>`, `struct`/`packed struct`, `gout`/`gin` | [docs/EN/main.md](docs/EN/main.md) |
| `!display!` | High-speed SIMD/SSE2 pixel output, `display.attach` LFB, `display.grab` capture | [docs/EN/display.md](docs/EN/display.md) |
| `!baremetal!` | VGA/TUI, RamFS/VFS, Multiboot2 LFB (`mb_fb_*`), `alloc_page`/`free_page` | [docs/EN/baremetal.md](docs/EN/baremetal.md) |
| `!asm!` / `!mmio!` | Inline `asm { ... }`, x86-64 CPU/port intrinsics, MMIO, barriers, `volatile` | [docs/EN/system_stack.md](docs/EN/system_stack.md) |
| `!interface!` (`!vd!`/`!vd+!`/`!vd++!`) | Reactive vector GUI engine, `blur`, `every(ms)`, tabs, sound bindings | [docs/EN/interface.md](docs/EN/interface.md) |
| `!2DGraphics!` / `!gfx3d!` / `!physics!` | 2D sprites/particles, 3D software rasterizer, XPBD physics | [docs/EN/library.md](docs/EN/library.md) |
| `!audio!` / `!keyboard!` / `!hardware!` | Wave synthesis & WAV/MP3 playback, PS/2 keyboard, CPU/RAM/GPU/PCI telemetry | [docs/EN/library.md](docs/EN/library.md) |
| `!ffi!` / `!langgen!` / `!GrassWeb!` | Dynamic C FFI, DSL engine, zero-dependency HTML5/CSS3/JS transpiler | [docs/EN/library.md](docs/EN/library.md) |

Full English reference index: [docs/EN/library.md](docs/EN/library.md) (Russian: [docs/RU/library.md](docs/RU/library.md)).

---

## IDE Support

- **VS Code Extension:** Located in `.vscode/extension/` (includes syntax highlighting, snippets, icons, and build shortcuts).
- **Visual Studio 2022/2026 Extension:** Located in `GrassGreen-VS/` (`F5`, `Ctrl+F5`, `Ctrl+Shift+B`, module-aware IntelliSense).
