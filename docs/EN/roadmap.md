# GrassGreen Architectural Roadmap (v4.0 → v5.0)

> **Status:** Delivered in **GrassGreen v5.0**  
> **Official Domain:** `grassgreen.info`  
> **Repository:** `github.com/m1oky/GrassGreen`  
> **Evolution:** Progression from the v4.x bytecode Stack VM to the v5.0 native systems compiler with SSA IR, COFF/ELF object emission, direct C/C++/NASM ABI interop, x86-64 bare-metal intrinsics, and the high-speed `!display!` graphics stack.

---

## 1. Core Architecture & Runtime (v4.x + v5.0 Native Backend)

- [x] **Freestanding Mode & PAL (`GrassHAL`):** zero `libc`/`libc++` dependency for OS kernels and standalone binaries.
- [x] **Arena Allocator & NaN-Boxing VM (`-r`):** computed-goto dispatch, 64-bit NaN-boxed values, and an x86-64 JIT compiler for hot loops (`--jit` / `-O3`).
- [x] **SSA GrassIR Native Compiler (`--native`):**
  - Custom SSA IR (`GrassIR`, `Mem2Reg`), optimization passes (`GrassIROptPasses`, `GrassAdvancedOpt`), and linear-scan register allocation for Win64 & SysV64.
  - Built-in x86-64 machine code encoder (`GrassX86Encoder`) emitting PE32+ (`.exe`), ELF64 (Linux), COFF (`.obj`), ELF (`.o`), and flat binaries (`.bin`) with zero external assemblers.
- [x] **Multithreading (`!thread!`):** native OS threads (`thread`, `async`), mutexes, and synchronization.

---

## 2. Systems Programming Stack & Hybrid OS Development (New in v5.0)

- [x] **Direct C / C++ / NASM Interop (`extern "C"` & `export "C"`):**
  - Import external C functions (including `...` variadics) and external global linker symbols.
  - Export unmangled C-ABI functions (`win64`, `sysv64`, `cdecl32`, `baremetal64`).
- [x] **Exact Binary Layout Control:**
  - `packed struct` (1-byte alignment, zero padding), fixed-width types (`u8`..`u64`, `i8`..`i64`, `usize`), typed pointers `ptr<T>`, and `volatile`.
- [x] **Full x86-64 Kernel Intrinsics (`!baremetal!` / `!asm!`):**
  - Port I/O (`inb`/`outb`, `inw`/`outw`, `ind`/`outd`, `io_wait`), interrupts & CPU control (`cli`, `sti`, `hlt`, `nop`, `pause`), control registers (`read_cr0`/`write_cr0` .. `CR4`), descriptor tables (`lgdt`, `lidt`, `ltr`), `invlpg`, `rdtsc`, `cpuid`, and inline `asm { ... }`.
- [x] **Multiboot 1 / Multiboot 2 LFB & Weak Kernel Allocators:**
  - Automatic Multiboot2 header with `1024x768x32` framebuffer tag and accessors `mb_fb_addr()`, `mb_fb_width()`, `mb_fb_height()`, `mb_fb_pitch()`, `mb_fb_bpp()`, `mb_mem_kb()`.
  - Overridable `weak` allocators `alloc_page()` / `free_page(addr)` (4 KB aligned) and `grass_alloc` / `grass_free`.
  - See [system_stack.md](system_stack.md) and [baremetal.md](baremetal.md).

---

## 3. v5.0 Graphics Stack (`!display!`, `!vd!`, `!vd+!`, `!vd++!`)

- [x] **High-Speed [`!display!`](display.md) Library:**
  - Scanline SIMD/SSE2 operations, zero per-frame allocations, and `dirty_bits` row tracking.
  - In `--freestanding` (RWQos): 128-bit `_mm_stream_si128` + `_mm_sfence()` streaming flushes to LFB with strictly forbidden MMIO reads (`get_pixel` reads RAM backbuf only).
  - Native host backends: DXGI Desktop Duplication / cached GDI `BitBlt` on Windows; X11 MIT-SHM (`dlopen`) + `/dev/fb0` on Linux.
  - Built-in 8×8 ASCII + Cyrillic bitmap font.
- [x] **Reactive Vector GUI (`!interface!`, `!vd!`, `!vd+!`, `!vd++!`):** reactive widgets, `blur`/`backdrop_blur`, `every(ms)` timers, and 2.5D/3D scenes.

---

## 4. Streaming I/O, Optimization & Tooling Ecosystem

- [x] **Streaming I/O:** `gout << ... << endl;` and `gin >> var;` via direct Win32 / Linux syscalls and bare-metal PS/2.
- [x] **Modularity & DSLs:** `#pragma once` `import`, `!langgen!`, `!ffi!`, `!GrassWeb!`, and the `gpm` package manager.
- [x] **Toolchain:** `grg` / `grassc` (`-r`, `--native`, `--freestanding`, `--emit-obj`, `--kernel`, `--multiboot`, `--iso`, `--sys`), Windows `setup.exe`, and VS Code / Visual Studio extensions.
