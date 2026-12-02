# `!baremetal!` Library — Bare-Metal, Terminal & OS Kernel Environment (v5.0)

The **`!baremetal!`** library (aliases: `!bm!`, `!kernel!`, `!BareMetal!`, also automatically enabled by `!vd+!`, `!VD+!`, `!vd!`, `!VD!`) provides dedicated primitives for direct terminal control, hardware interaction, and standalone operating system kernels (**RWQos** / GrassGreen Bare-Metal Kernel).

It eliminates external runtime dependencies when building standalone tools, system shells, TUI dashboards, and bootable OS images. Execution is supported both inside GrassVM (`-r`) and on bare metal (`--kernel`, `--multiboot`, `--iso`, `--sys`, `--freestanding`, `--native --freestanding`).

*Note:* The `!gui!` directive belongs to the desktop `!interface!` library and does not activate `!baremetal!`. Use `!baremetal!` or `!vd+!` to enable bare-metal features.

---

## Including the Library

```grass
!GrassGreen!
!baremetal!

int main() {
    // Terminal and bare-metal kernel code
    return 0;
}
```

---

## 1. VGA Color Palette & Terminal Output

The library includes a standard 16-color VGA palette model as well as a HEX-to-VGA converter using Euclidean distance in 3D RGB space.

### Standard VGA Color Table

| Color Name | Numeric Code | RGB Value | Description |
| :--- | :--- | :--- | :--- |
| `"black"` | `0` | `RGB(0, 0, 0)` | Black |
| `"blue"` | `1` | `RGB(0, 0, 170)` | Dark Blue |
| `"green"` | `2` | `RGB(0, 170, 0)` | Green |
| `"cyan"` / `"aqua"` | `3` | `RGB(0, 170, 170)` | Cyan |
| `"red"` | `4` | `RGB(170, 0, 0)` | Dark Red |
| `"magenta"` / `"purple"` | `5` | `RGB(170, 0, 170)` | Magenta / Purple |
| `"brown"` | `6` | `RGB(170, 85, 0)` | Brown |
| `"light_gray"` / `"gray"` | `7` | `RGB(170, 170, 170)` | Light Gray (default console text) |
| `"dark_gray"` | `8` | `RGB(85, 85, 85)` | Dark Gray |
| `"light_blue"` | `9` | `RGB(85, 85, 255)` | Light Blue |
| `"light_green"` | `10` | `RGB(85, 255, 85)` | Light Green (signature GrassGreen color) |
| `"light_cyan"` | `11` | `RGB(85, 255, 255)` | Light Cyan |
| `"light_red"` | `12` | `RGB(255, 85, 85)` | Light Red |
| `"light_magenta"` | `13` | `RGB(255, 85, 255)` | Light Magenta / Pink |
| `"yellow"` | `14` | `RGB(255, 255, 85)` | Yellow |
| `"white"` | `15` | `RGB(255, 255, 255)` | Bright White |

### Color Management Functions

| Function | Returns | Description |
| :--- | :--- | :--- |
| `color(fg)` | `int` | Sets foreground text color `fg`. Accepts a color name (`"green"`, `"light_cyan"`), numeric index (`0`-`15`), or HEX code (`"#00FF00"`, `"#333"`). |
| `color(fg, bg)` | `int` | Sets both foreground `fg` and background `bg` colors. Supports names, indices, and HEX codes. |

---

## 2. Screen Clearing & Protected Lines (`not_clear`)

Interactive terminals and OS consoles often need to clear dynamic output while preserving a persistent header, status bar, or OS banner. The `not_clear` mechanism handles this automatically.

| Statement / Function | Description |
| :--- | :--- |
| `clear;` / `clear()` / `cls;` / `cls()` | Hardware screen clear. All lines printed under `not_clear` protection are automatically redrawn immediately after clearing. |
| `clear_all()` / `cls_all()` | Full screen clear that also resets the protected lines buffer. |
| `not_clear { ... }` | Block statement. All console output inside the braces is automatically recorded in the protected lines buffer. |
| `not_clear;` / `not_clear_on()` / `not_clear(1)` | Enables persistent protected output mode. Subsequent `gout` lines are retained and restored on `clear`. |
| `clearable;` / `not_clear_off()` / `not_clear(0)` | Disables line protection. Subsequent output is cleared normally. |

---

## 3. Raw Key Polling

For interactive shells, games, and system menus, `read_key()` reads a single key press in raw mode without waiting for Enter.

| Function | Returns | Description |
| :--- | :--- | :--- |
| `read_key()` | `string` | Blocking single-key read. Returns the printable character or a named control key string. |

### Returned Key Strings
- **Printable characters:** `"a"`, `"B"`, `"1"`, `";"`, `"/"`, etc.
- **Control keys:** `"ENTER"`, `"ESC"`, `"SPACE"`, `"BACKSPACE"`, `"TAB"`.
- **Navigation arrows:** `"UP"`, `"DOWN"`, `"LEFT"`, `"RIGHT"`.
- **Document navigation:** `"HOME"`, `"END"`, `"DELETE"`, `"PAGE_UP"`, `"PAGE_DOWN"`.
- **Extended codes:** `"EXT_<code>"` for special keyboard sequences.

---

## 4. Text User Interface (TUI) Widgets

Built-in console UI drawing procedures:

| Function | Returns | Description |
| :--- | :--- | :--- |
| `draw_box(x, y, w, h, [title], [fg], [bg])` | `int` | Draws a rectangular frame of width `w` and height `h` at top-left `(x, y)`. Optionally accepts `title`, border color `fg` (default `light_green`), and background `bg` (default `black`). |
| `menu(title, options)` | `int` | Runs an interactive menu with `title` and string array `options`. Navigate with `UP`/`DOWN` and confirm with `ENTER`/`SPACE`. Returns the 0-based selected index or `-1` on `ESC`. |
| `progress_bar(x, y, width, percent, [fg], [bg])` | `int` | Draws a progress bar at `(x, y)` of total `width` characters filled to `percent` (`0..100`). Format: `[=====.....] 50%`. |

---

## 5. PC Power Management

Low-level calls for rebooting and shutting down the machine:

| Statement / Function | Description |
| :--- | :--- |
| `reboot;` / `reboot()` | Performs a hardware system reset. On bare metal, triggers PCI reset port `0xCF9`, 8042 keyboard controller reset (`0x64`), and CPU Triple Fault fallback. |
| `poweroff;` / `poweroff()` | Powers off the machine. On bare metal, writes to ACPI/QEMU (`0x604`), Bochs (`0xB004`), VirtualBox (`0x4004`), and APM shutdown ports, or exits GrassVM. |

---

## 6. Virtual & Physical File System (RamFS / VFS)

Built-in in-memory file system (RamFS / VFS) enabling directory trees without physical block storage or importing host directories.

### Declarative `virtual_struct`

The `virtual_struct { ... }` syntax defines an in-memory folder and file hierarchy directly in source code, supporting `folder`/`dir` and `file`:

```grass
virtual_struct {
    folder system {
        file "kernel.sys", "GrassGreen Kernel v5.0";
        file "config.sys", "DISPLAY=LFB_1024X768X32;MODE=GRAPHICS;GUI=VD+";
    };
    dir users {
        file "readme.txt", "Welcome to RWQos Bare-Metal!";
    };
    folder apps {};
    file "autorun.bat", "gui";
    file "notes.txt";
};
```

Names inside `virtual_struct` can be written as string literals (`"readme.txt"`) or bare identifiers (`system`), and arbitrary executable expressions are permitted inside the block.

### VFS Commands and Functions

VFS commands support both parenthesized function-call syntax and concise shell-style statements:

| Statement / Function | Returns | Description |
| :--- | :--- | :--- |
| `physical_struct("host_path")` | `int` | Recursively scans and imports host directory `host_path` into the RamFS root. |
| `pwd;` / `pwd()` | `string` | Prints and returns the current VFS working directory (e.g., `"/"` or `"/system"`). |
| `cd <path>;` / `cd("<path>")` | `int` | Changes the current VFS directory (`cd system;`, `cd ..;`, `cd /;`). Bare `cd;` returns to `"/"`. Returns `1` on success, `0` on failure. |
| `ls;` / `ls([flags])` | `string` | Prints and returns the contents of the current directory (`[system]` for folders). Flag `"-a"` shows hidden entries. *(Requires prior `virtual_struct` or `physical_struct` initialization.)* |
| `cr_folder("name")` | `int` | Creates a new folder in the current VFS directory. |
| `cr_file("name", ["content"])` | `int` | Creates a new file with optional initial content in the current VFS directory. |
| `copy("src", "dst")` | `int` | Copies `src` to `dst` within the current directory. |
| `move("src", "dst")` | `int` | Moves or renames `src` to `dst`. |
| `delete("path")` | `int` | Deletes the specified file or directory. |
| `cat <file>;` / `cat("<path>")` / `read_file("<path>")` | `string` | Prints and returns the text contents of a VFS file. |
| `not_show("name")` | `int` | Marks a file or folder as hidden (excluded from default `ls` output). |
| `specSign_show(flag)` | `int` | Controls global visibility of hidden entries (`"-a"` to show, `"-h"` or `"hide"` to hide). |

*Output behavior:* `ls`, `pwd`, and `cat` print directly to the terminal, so `pwd;` or `cat("file.txt");` does not need an extra `gout <<`.

---

## 7. Command Shell & VD+ Console Environment

| Function | Returns | Description |
| :--- | :--- | :--- |
| `bm_exec("cmd")` | `int` | Passes a command string to the built-in RWQos Baremetal shell interpreter. |
| `gui;` / `gui()` / `vd;` / `vd()` / `vd_desktop;` / `vd_desktop()` | `int` | Launches the VD+ Desktop console dashboard showing kernel status, filesystem state, and hardware summary. |

### `bm_exec` Shell Commands:
- `help` — lists built-in commands.
- `ls [-a]` — lists files and directories.
- `cd <dir>` — changes directory.
- `pwd` — prints current working directory.
- `cat <file>` / `read <file>` — prints file contents.
- `disp` — queries memory manager and hardware status.
- `gui` / `vd` / `desktop` — launches VD+ Desktop.
- `clear` / `cls` — clears terminal while preserving `not_clear` headers.
- `reboot` — hardware reboot.
- `poweroff` — machine power-off.

---

## 8. Multiboot 1 / Multiboot 2 Bootloader Information (New in v5.0)

When building kernels with `--kernel` or `--multiboot`, GrassGreen automatically emits both a **Multiboot 1** header (`0x1BADB002`) and an 8-byte-aligned **Multiboot 2** header (`0xE85250D6`) containing tag 5 (framebuffer request **`1024x768x32`**). The boot stub parses the GRUB/QEMU info structures and populates `grass_multiboot_info`.

### `GrassMultibootInfo` Layout (for Hybrid C Kernels)

```c
typedef struct GrassMultibootInfo {
    uint64_t fb_addr;   // +0:  Linear Framebuffer address
    uint32_t fb_width;  // +8:  Screen width in pixels
    uint32_t fb_height; // +12: Screen height in pixels
    uint32_t fb_pitch;  // +16: Scanline stride in bytes
    uint8_t  fb_bpp;    // +20: Bits per pixel (e.g. 32)
    uint8_t  pad[3];
    uint64_t mem_kb;    // +24: Detected physical RAM in KiB
} GrassMultibootInfo;

extern GrassMultibootInfo grass_multiboot_info; // weak default symbol
```

### Multiboot Accessor Functions

| Function | Returns | Description |
| :--- | :--- | :--- |
| `mb_fb_addr()` | `u64` (`int`) | Linear Framebuffer base address (defaults to `0xE0000000` or populated by GRUB/QEMU/bootloader). |
| `mb_fb_width()` | `u32` (`int`) | Framebuffer width in pixels (default `1024`). |
| `mb_fb_height()` | `u32` (`int`) | Framebuffer height in pixels (default `768`). |
| `mb_fb_pitch()` | `u32` (`int`) | Scanline pitch in bytes (default `4096`). |
| `mb_fb_bpp()` | `u8` (`int`) | Bits per pixel (default `32`). |
| `mb_mem_kb()` | `u64` (`int`) | Total detected RAM in KiB (default `131072`, i.e. 128 MiB, or populated from Multiboot). |

In `--native --freestanding` mode, `grass_multiboot_info`, `mb_fb_*`, and `mb_mem_kb` are emitted as `weak` symbols so your C bootloader stub can populate `grass_multiboot_info` directly or supply strong overrides.

---

## 9. Weak Kernel Page & Heap Allocators (New in v5.0)

For standalone execution in `--freestanding` without an external libc, the GrassGreen native backend emits `weak` default allocators that are automatically overridden if your C kernel defines strong symbols.

### 4 KB Kernel Page Allocator

| Function | Parameter Types | Returns | Description |
| :--- | :--- | :--- | :--- |
| `alloc_page()` | `—` | `u64` (`int`) | Allocates a single **4096-byte** page strictly aligned to a 4 KB boundary (`(addr & 4095) == 0`). Returns `0` when the pool is exhausted (default weak pool provides 256 pages plus a free-list). |
| `free_page(addr)` | `u64` / `ptr<void> addr` | `void` | Returns the 4 KB page `addr` to the free-list for immediate reuse by subsequent `alloc_page()` calls. Safely ignores `0` and unaligned pointers. |

### Kernel Heap Allocator (`grass_alloc` / `grass_free`)

| Symbol (C ABI) | C Signature | Description |
| :--- | :--- | :--- |
| `grass_alloc(size)` | `uint8_t* grass_alloc(size_t size)` | Used by `alloc(size)`, strings, and dynamic arrays in `--freestanding`. The default weak implementation is a 16-byte-aligned bump allocator backed by a 1 MiB `.bss` pool. |
| `grass_free(ptr)` | `void grass_free(uint8_t* p)` | Called by `free(ptr)` and RAII cleanups. The default weak implementation is a no-op; linking your own C slab/buddy allocator overrides both symbols cleanly. |

---

## 10. Interop Between `!baremetal!` and `!display!` (RWQos Graphics Kernel)

Combining `!baremetal!` and `!display!` lets you build a full graphical RWQos OS kernel:
1. `!baremetal!` supplies `mb_fb_*()`, `alloc_page()`/`free_page()`, and CPU/port intrinsics (`cli`, `sti`, `inb`, `outb`, `rdtsc`, `cpuid`, `lgdt`, `lidt`, `read_cr3`/`write_cr3`).
2. `!display!` binds to the reported LFB and RAM backbuffer via `display.attach(mb_fb_addr(), backbuf, mb_fb_width(), mb_fb_height(), mb_fb_pitch())`.
3. All OS UI rendering (`clear`, `rect`, `box`, `line`, `text`, `blit`, `copy`) runs in RAM via SIMD/SSE2, and `display.show()` streams only dirty scanlines to the LFB using 128-bit `_mm_stream_si128` + `_mm_sfence()`.

See [display.md](display.md) for the full `!display!` reference and [system_stack.md](system_stack.md) for `extern "C"`, `export "C"`, `packed struct`, and x86-64 intrinsics.

---

## 11. Compiling Standalone Kernels & Bootable Images (GrassBoot)

The GrassGreen compiler (`grassc` / `grg`) includes a dedicated pipeline for building standalone bare-metal kernels and bootable media without external tools:

| Compiler Flag | Output Format | Description |
| :--- | :--- | :--- |
| `--kernel` | `.bin` | Compiles a raw binary kernel image with entry point `0x00100040` and Multiboot 1/2 headers (requesting `1024x768x32` LFB). |
| `--multiboot` | `.bin` | Generates a binary kernel compatible with GRUB and QEMU Multiboot loaders. |
| `--iso` | `.iso` | Builds a standalone bootable ISO image (El Torito No-Emulation, 38 sectors) ready for USB or QEMU/VirtualBox. |
| `--sys` | `.sys` | Compiles a kernel device driver / system module in GSYS format. |
| `--freestanding` | Any | Compiles without host OS runtime or C++ standard library dependencies. |
| `--native --freestanding --emit-obj` | `.obj` / `.o` | Emits native COFF (Win64) or ELF (SysV64) object files with weak `grass_alloc`, `alloc_page`, and `grass_multiboot_info` symbols for hybrid C + GrassGreen kernels. |

### Build & Emulator Commands

```bash
# Build a raw binary OS kernel
grg --kernel -o kernel.bin main.grass

# Build a bootable ISO image
grg --iso -o myos.iso main.grass

# Emit a native object file for a hybrid C + GrassGreen RWQos kernel
grg --native --freestanding --abi sysv64 --emit-obj rwqos_mod.o main.grass

# Boot the kernel directly in QEMU
qemu-system-x86_64 -kernel kernel.bin

# Boot the ISO image in QEMU
qemu-system-x86_64 -cdrom myos.iso
```

---

## 12. Practical Examples

### Example 1. Persistent Console Header & Dynamic Terminal

```grass
!GrassGreen!
!baremetal!

int main() {
    color("light_green", "black");

    // Persistent header preserved across subsequent clear calls
    not_clear {
        gout << "========================================" << endl;
        gout << "  RWQos KERNEL v5.0 | BAREMETAL CONSOLE " << endl;
        gout << "========================================" << endl;
    }

    gout << "Loading system modules..." << endl;
    gout << "Initializing interrupt controllers..." << endl;

    // Clears transient lines while restoring the header
    clear;

    gout << "Terminal ready for commands." << endl;
    return 0;
}
```

### Example 2. Interactive TUI Menu & Progress Bar

```grass
!GrassGreen!
!baremetal!

int main() {
    clear;
    draw_box(2, 2, 45, 12, "SYSTEM MENU", "light_cyan", "black");

    take options = [
        "1. Launch VD+ Desktop",
        "2. Verify RamFS integrity",
        "3. Reboot system",
        "4. Power off"
    ];

    take choice = menu("Select an action:", options);

    if (choice == 0) {
        gui;
    } else if (choice == 1) {
        draw_box(5, 15, 40, 5, "Checking RamFS", "yellow", "black");
        for (take p = 0; p <= 100; p = p + 25) {
            progress_bar(7, 17, 34, p, "light_green", "black");
        }
    } else if (choice == 2) {
        reboot;
    } else if (choice == 3) {
        poweroff;
    }

    return 0;
}
```

### Example 3. Virtual Filesystem & Navigation

```grass
!GrassGreen!
!baremetal!

int main() {
    // Declarative RamFS hierarchy
    virtual_struct {
        folder system {
            file "kernel.sys", "GrassGreen Kernel v5.0";
            file "boot.cfg", "TIMEOUT=5;DEFAULT=0";
        };
        dir docs {
            file "manual.txt", "RWQos Baremetal Reference Guide";
        };
        file "autorun.bat", "gui";
    };

    // Navigation and inspection
    cd system;
    pwd;

    gout << "Directory listing:" << endl;
    ls;

    gout << "Contents of kernel.sys:" << endl;
    cat("kernel.sys");

    // Execute shell command via built-in interpreter
    bm_exec("pwd");
    return 0;
}
```

### Example 4. RWQos Graphical Kernel with Multiboot2 LFB, `alloc_page`, and `!display!`

```grass
!baremetal!
!display!

export "C" u64 rwqos_boot_graphics(ptr<void> ram_backbuf) {
    // 1. Read LFB geometry and RAM size from Multiboot 1/2
    u64 fb_addr = mb_fb_addr();
    u32 w       = (u32)mb_fb_width();
    u32 h       = (u32)mb_fb_height();
    u32 pitch   = (u32)mb_fb_pitch();
    u8  bpp     = (u8)mb_fb_bpp();
    u64 mem_kb  = mb_mem_kb();

    if (fb_addr == 0 || bpp != 32 || mem_kb < 65536) {
        return 1;
    }

    // 2. Allocate a 4 KB aligned kernel page and verify read/write
    u64 scratch_page = alloc_page();
    if (scratch_page == 0 || (scratch_page & 4095) != 0) {
        return 2;
    }
    ptr<u64> p = (ptr<u64>)scratch_page;
    p[0] = 0x5257516F735F7635; // "RWQos_v5"
    free_page(scratch_page);

    // 3. Attach !display! to physical LFB and RAM backbuffer
    if (!display.attach((ptr<void>)fb_addr, ram_backbuf, (i64)w, (i64)h, (i64)pitch)) {
        return 3;
    }

    u32 bg  = display.rgb(12, 18, 28);
    u32 grn = display.rgb(34, 197, 94);
    u32 wht = display.rgb(255, 255, 255);

    display.clear(bg);
    display.box(12, 12, (i64)w - 24, (i64)h - 24, grn);
    display.rect(28, 28, 320, 40, grn);
    display.text(40, 42, "RWQos v5.0 Multiboot2 Graphics", wht);
    display.show();

    return 0;
}
```
