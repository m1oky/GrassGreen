# GrassGreen v5.1.0 Standard Library Catalog

Below is the catalog of GrassGreen v5.1.0 standard libraries and system modules. For the low-level systems stack (`extern "C"` / `"C++"`, `export "C"` / `"C++"`, `packed struct`, `ptr<T>`, `usize`, x86-64 intrinsics), see [system_stack.md](system_stack.md).

| # | Directive | Purpose | Documentation |
| :--- | :--- | :--- | :--- |
| 1 | `!GrassGreen!` | Core runtime library. Primitive & fixed-width types (`u8`–`u64`, `i8`–`i64`, `usize`, `ptr<T>`), `gout`/`gin` streaming I/O, `struct`/`packed struct`, strings, and control flow. | [main.md](main.md) |
| 2 | `!display!` | **New in v5.0:** high-speed direct pixel rendering & screen capture engine with zero per-frame allocations, SIMD/SSE2 scanlines, `dirty_bits` tracking, DXGI/GDI (Windows), X11 MIT-SHM / `/dev/fb0` (Linux), and 128-bit streaming LFB flushes for RWQos (`--freestanding`). | [display.md](display.md) |
| 3 | `!interface!` (aliases `!vd!`, `!vd+!`, `!vd++!`) | Vector GUI engine (Direct3D 11, OpenGL 3.3+, Software FB): 11 glass materials, custom SFNT fonts (`load_font` / `font-file`), `align(center)` layout, 2.5D/3D scenes, `every(ms)` timers, and `--gui-located` layout editor. | [interface.md](interface.md) |
| 4 | `!baremetal!` (aliases `!bm!`, `!kernel!`, `!BareMetal!`, `!vd+!`, `!vd!`) | Bare-metal & RWQos OS environment: VGA/HEX palette, `not_clear` protection, `read_key()`, TUI widgets, `reboot`/`poweroff`, RamFS/VFS (`virtual_struct`), Multiboot 1/2 info (`mb_fb_*`, `mb_mem_kb`), weak page allocator `alloc_page`/`free_page`, and x86-64 intrinsics. | [baremetal.md](baremetal.md) |
| 5 | `!asm!` | Built-in kernel assembler (`asm { ... }`, `asm("...")`, x86-64 instructions, `CR0`–`CR4` control registers, `lgdt`/`lidt`/`ltr`, `invlpg`, `rdtsc`, `cpuid`, port I/O, and `cli`/`sti`/`hlt`). | [asm.md](asm.md) |
| 6 | `!mmio!` (aliases `!io!`, `!hw!`) | Direct physical memory access (`mmio_read8/16/32/64`, `mmio_write8/16/32/64`), x86 I/O ports (`inb`/`inw`/`ind`/`outb`/`outw`/`outd`), memory barriers, and `volatile`. | [mmio.md](mmio.md) |
| 7 | `!keyboard!` (aliases `!kbd!`, `!ps2!`, `!PS2Keyboard!`) | PS/2 keyboard controller library: `0x60`/`0x64` port polling, scancodes, modifiers, and line input with Backspace. | [keyboard.md](keyboard.md) |
| 8 | `!hardware!` (aliases `!hw!`, `!sysinfo!`, `!device!`) | Hardware telemetry: CPU (CPUID, cores, clocks, cache), RAM (size, speed, DMI), disks, network, GPU, motherboard, BIOS, and PCI bus. | [hardware.md](hardware.md) |
| 9 | `!database!` | Built-in GSE database engine (`.gdb` files, tables, key-value store, hashing, and encryption). | [gdb.md](gdb.md) |
| 10 | `!FastMath!` | Fast math operations (trigonometry, `lerp`, abs, rounding). | [fastmath.md](fastmath.md) |
| 11 | `!CoreMath!` | High-precision math, cryptography (`sha256`, `pow_mod`, `crypto_rand`), and quantum circuit simulator. | [coremath.md](coremath.md) |
| 12 | `!math3d!` | 3D math and linear algebra (`Vec3`, 4×4 matrices `m4_*`). | [math3d.md](math3d.md) |
| 13 | `!gfx3d!` | 3D software rasterizer, meshes, cameras, lighting, `.obj` loader, and bare-metal framebuffer binding. | [gfx3d.md](gfx3d.md) |
| 14 | `!physics!` | Real-time Extended Position-Based Dynamics (XPBD): rigid bodies, cloth, constraints, impulses, and raycasting. | [physics.md](physics.md) |
| 15 | `!2DGraphics!` (aliases `!2d!`, `!gfx2d!`) | Cross-platform 2D engine: sprites, frame animation, 2D camera, particles, and framebuffer binding. | [2DGraphics.md](2DGraphics.md) |
| 16 | `!audio!` | Native audio engine: procedural waveform synthesis (`sine`, `square`, `triangle`, `sawtooth`), tones, and audio file playback. | [audio.md](audio.md) |
| 17 | `!GrassWeb!` | Web frontend DSL and zero-dependency HTML5 + CSS3 + Vanilla JS compiler. | [WEB.md](WEB.md) |
| 18 | `!memory!` | Process memory management, Arena Allocator, raw buffers, and endian packing (`pack_u16`/`u32`/`u64`). | [memory.md](memory.md) |
| 19 | `!random!` | Pseudorandom number and string generator. | [random.md](random.md) |
| 20 | `!time!` | System clock, monotonic timers, and profiling (`start_time`, `stop_time`, `sleep_ms`). | [time.md](time.md) |
| 21 | `!GrassNet!` | TCP/IP networking, HTTP/HTTPS requests, DNS lookup, ping, and socket servers. | [GrassNet.md](GrassNet.md) |
| 22 | `!json!` | JSON parser, builder, validator, and minifier. | [json.md](json.md) |
| 23 | `!sys!` | OS integration, clipboard, environment variables, and command-line arguments (`cli_args()`). | [sys.md](sys.md) |
| 24 | `!proc!` | OS process management (`proc_find`, `proc_kill`, `proc_mem`, `proc_list`). | [proc.md](proc.md) |
| 25 | `!fsys!` | Filesystem and binary I/O (`fs_read_bytes`, `fs_write_bytes`, directory operations). | [fsys.md](fsys.md) |
| 26 | `!tg!` | Telegram Bot development via the official HTTP Bot API. | [tg.md](tg.md) |
| 27 | `!thread!` (alias `!async!`) | OS threads, background async tasks, and mutexes. | [thread.md](thread.md) |
| 28 | `!ffi!` | Universal FFI: dynamic `.dll`/`.so` loading, symbol lookup, and C function calls from VM scripts. | [ffi.md](ffi.md) |
| 29 | `!langgen!` | High-level DSL and programming language creation engine. | [langgen.md](langgen.md) |
