# `!display!` Library — High-Speed Graphics Output & Screen Capture (v5.0)

The **`!display!`** library (`display` namespace) is GrassGreen v5.0's high-speed direct pixel rendering and screen capture engine with zero per-frame allocations, scanline SIMD/SSE2 pipelines, and a unified API across all execution modes:

- **`--native`** — standalone native executables (`.exe` / ELF) backed by cached Win32 GDI `BitBlt` + DXGI Desktop Duplication on Windows, or X11 MIT-SHM (`dlopen`) + `/dev/fb0` on Linux.
- **`-r` (GrassVM)** — fast bytecode execution in GrassVM with direct forwarding of `display.*` calls to the native `GrassDisplay` engine.
- **`--freestanding`** — bare-metal and **RWQos** OS kernel operation via `display.attach(...)` with 128-bit SSE2 streaming flushes to the Linear Framebuffer and strictly forbidden MMIO reads.

---

## Including the Library

```grass
!GrassGreen!
!display!

int main() {
    if (!display.init(800, 600, "GrassGreen Display v5.0")) {
        return 1;
    }
    // ...
    display.close();
    return 0;
}
```

> **Note for `--freestanding`:** in freestanding OS kernel mode `!GrassGreen!` is optional — `!display!` (and optionally `!baremetal!`) is sufficient. All rendering in this mode binds to a physical LFB and a RAM backbuffer via `display.attach(...)`.

---

## 1. Complete `display` Namespace Function Reference

Colors are packed in 32-bit `0xAARRGGBB` (32 bpp) format.

| Function | Parameter Types | Returns | Description |
| :--- | :--- | :--- | :--- |
| `display.init(w, h, title)` | `int w, int h, string title` | `bool` | Creates a `w × h` graphics window titled `title` (in `--native` and `-r`). In `--freestanding`, verifies that a backbuffer is already bound via `display.attach()`. |
| `display.attach(lfb_addr, backbuf_addr, w, h, pitch)` | `ptr<void> lfb_addr, ptr<void> backbuf_addr, int w, int h, int pitch` | `bool` | Attaches a physical Linear Framebuffer (`lfb_addr`) and a RAM backbuffer (`backbuf_addr`) with resolution `w × h` and scanline stride `pitch` (bytes/row). |
| `display.width()` | `—` | `int` | Returns the current width of the active canvas/screen in pixels. |
| `display.height()` | `—` | `int` | Returns the current height of the active canvas/screen in pixels. |
| `display.rgb(r, g, b)` | `int r, int g, int b` | `int` (`u32`) | Packs `r, g, b` (`0..255`) into an opaque `0xFFRRGGBB` color value. |
| `display.rgba(r, g, b, a)` | `int r, int g, int b, int a` | `int` (`u32`) | Packs `r, g, b, a` (`0..255`) into a 32-bit `0xAARRGGBB` color value. |
| `display.clear(color)` | `int color` | `void` | Fills the entire RAM backbuffer with `color` using the SSE2/64-bit pipeline and marks the whole frame dirty. |
| `display.pixel(x, y, color)` | `int x, int y, int color` | `void` | Bounds-checked write of pixel `(x, y)` into `backbuf`, marking row `y` in `dirty_bits`. |
| `display.get_pixel(x, y)` | `int x, int y` | `int` (`u32`) | Reads the 32-bit pixel color at `(x, y)` **strictly from the cached RAM backbuffer** (never reads MMIO LFB). Returns `0` if out of bounds. |
| `display.rect(x, y, w, h, color)` | `int x, int y, int w, int h, int color` | `void` | Draws a filled `w × h` rectangle at `(x, y)` with automatic clipping and SSE2 scanline fills. |
| `display.box(x, y, w, h, color)` | `int x, int y, int w, int h, int color` | `void` | Draws a 1-pixel outline rectangle of size `w × h` at `(x, y)`. |
| `display.line(x1, y1, x2, y2, color)` | `int x1, int y1, int x2, int y2, int color` | `void` | Draws a line from `(x1, y1)` to `(x2, y2)` (fast horizontal/vertical paths + Bresenham's algorithm). |
| `display.text(x, y, str, color)` | `int x, int y, string str, int color` | `void` | Renders a UTF-8 string using the built-in **8×8** bitmap font (supporting **ASCII** `0x20..0x7E` and **Cyrillic** `А-Я`, `а-я`, `Ё`, `ё`, plus `\n`, `\r`, `\t`). |
| `display.blit(src_ptr, x, y, w, h)` | `ptr<void> src_ptr, int x, int y, int w, int h` | `void` (`bool` in C-ABI) | Copies a 32-bit pixel buffer `src_ptr` of size `w × h` into `(x, y)` in the backbuffer with clipping. |
| `display.grab(dst_ptr, x, y, w, h)` | `ptr<void> dst_ptr, int x, int y, int w, int h` | `bool` | Captures a `w × h` region at `(x, y)` into `dst_ptr`. Reads from `backbuf` if a display is initialized, or captures the **host desktop** (screenshot) otherwise. |
| `display.copy(src_x, src_y, dst_x, dst_y, w, h)` | `int src_x, int src_y, int dst_x, int dst_y, int w, int h` | `void` | Intra-framebuffer rectangular copy with proper **overlap handling** (ideal for terminal/console scrolling). |
| `display.show()` | `—` | `void` | Presents accumulated dirty scanlines (`dirty_bits`) to the screen/LFB, pumps OS window events, and resets dirty tracking. |
| `display.show_rect(x, y, w, h)` | `int x, int y, int w, int h` | `void` | Immediately flushes only the specified `(x, y, w, h)` rectangle to the screen/LFB. |
| `display.open()` | `—` | `bool` | Returns whether the display/window is open (pumps Win32 / X11 events; always returns `true` in `--freestanding`). |
| `display.close()` | `—` | `void` | Closes the window, releases platform handles (DXGI/GDI/X11/SHM/`/dev/fb0`), and resets display state. |

---

## 2. High-Speed Pipeline Architecture (v5.0)

`GrassDisplay` is engineered for 60+ FPS desktop rendering and bare-metal OS kernels with zero runtime overhead:

1. **Scanline SIMD / SSE2 Operations (`fast_fill_u32`, `fast_copy_u32`, `fast_move_u32`):**
   - Fills, copies, and overlapping backward/forward moves execute via 128-bit SSE2 instructions (`_mm_load_si128` / `_mm_loadu_si128` / `_mm_store_si128`) at 4 or 16 pixels per iteration with 16-byte alignment (and a CRT-free 64-bit fallback).
2. **Zero Per-Frame Allocations:**
   - Once `display.init()` or `display.attach()` completes, all buffers are reused. Drawing primitives, rendering text, scrolling, and presenting frames perform zero `malloc`/`free` calls.
3. **Dirty Scanline Tracking (`dirty_bits` + Bounding Box):**
   - Tracks a dirty bounding box (`dirty_x0..dirty_x1`, `dirty_y0..dirty_y1`) plus a fixed per-row bitset `uint64_t dirty_bits[128]` (supporting up to `8192` scanlines with zero heap allocations).
   - `display.show()` transmits only modified rows.
4. **`--freestanding` Mode (128-bit SSE2 Streaming Flush & Forbidden MMIO Reads):**
   - Every read (`get_pixel`, `grab`, `copy`) operates **strictly on the cached RAM backbuffer**. MMIO Linear Framebuffer reads are never issued, avoiding severe PCIe/VGA bus stalls.
   - Frame presentation (`show`, `show_rect`) uses non-temporal 128-bit streaming stores (`_mm_stream_si128`) into `lfb_addr` followed by `_mm_sfence()`.
5. **Host OS Native Backends:**
   - **Windows:** cached `CreateDIBSection` + `BitBlt` for window presentation; desktop capture in `display.grab()` uses **DXGI Desktop Duplication** (`d3d11.dll` / `IDXGIOutputDuplication`) with automatic fallback to cached GDI `BitBlt`.
   - **Linux:** dynamic `dlopen` loading of `libX11.so.6` and `libXext.so.6` (zero link-time X11 dependencies) with zero-copy **X11 MIT-SHM** (`XShmPutImage` / `XShmGetImage`), standard `XImage` fallback, and automatic `/dev/fb0` `mmap` fallback when `DISPLAY` is unset.

---

## 3. Practical Examples

### Example 1. Desktop Graphics Window (`--native` or `-r`)

```grass
!GrassGreen!
!display!
!time!

int main() {
    take W = 640;
    take H = 480;
    if (!display.init(W, H, "GrassGreen !display! Demo")) {
        return 1;
    }

    u32 bg  = display.rgb(16, 24, 32);
    u32 grn = display.rgb(34, 197, 94);
    u32 wht = display.rgb(255, 255, 255);
    u32 acc = display.rgba(56, 189, 248, 255);

    take x = 20;
    while (display.open()) {
        display.clear(bg);
        display.box(10, 10, W - 20, H - 20, grn);
        display.rect(x, 120, 140, 80, acc);
        display.line(20, 240, W - 20, 240, grn);
        display.text(24, 30, "GrassGreen v5.0 !display! Hello World!", wht);
        display.show();

        x = (x + 4) % (W - 160);
        sleep_ms(16);
    }

    display.close();
    return 0;
}
```

Build and run:
```bash
# Run in GrassVM
grg -r window_demo.grass

# Or compile to a native executable
grg --native window_demo.grass -o window_demo.exe -r
```

---

### Example 2. Screen Region Capture / Screenshot (`display.grab`)

Calling `display.grab()` **before** `display.init()` captures pixels directly from the host desktop (DXGI / GDI on Windows, X11 MIT-SHM / `/dev/fb0` on Linux):

```grass
!GrassGreen!
!display!

int main() {
    take cap_w = 320;
    take cap_h = 200;
    ptr<u32> shot = (ptr<u32>)alloc(cap_w * cap_h * 4);
    if (shot == nullptr) {
        return 1;
    }

    // Capture top-left region of the desktop (0, 0, 320, 200)
    if (!display.grab(shot, 0, 0, cap_w, cap_h)) {
        gout << "Failed to capture desktop region" << endl;
        free(shot);
        return 2;
    }

    // Preview the captured region inside a window
    if (display.init(cap_w + 40, cap_h + 60, "Screen Grab Preview")) {
        display.clear(display.rgb(15, 23, 42));
        display.text(20, 14, "Captured Desktop Region:", display.rgb(34, 197, 94));
        display.blit(shot, 20, 36, cap_w, cap_h);
        display.show();

        while (display.open()) {
            display.show();
        }
        display.close();
    }

    free(shot);
    return 0;
}
```

---

### Example 3. Bare-Metal OS Graphics in RWQos (`--freestanding` + `display.attach`)

In a freestanding OS kernel, video mode parameters come from Multiboot2 via `!baremetal!` (`mb_fb_addr()`, `mb_fb_width()`, `mb_fb_height()`, `mb_fb_pitch()`), while the RAM backbuffer is bound alongside the physical LFB via `display.attach()`:

```grass
!baremetal!
!display!

export "C" u64 kernel_graphics_entry(ptr<void> ram_backbuf) {
    ptr<void> lfb = (ptr<void>)mb_fb_addr();
    i64 w     = mb_fb_width();
    i64 h     = mb_fb_height();
    i64 pitch = mb_fb_pitch();

    if (!display.attach(lfb, ram_backbuf, w, h, pitch)) {
        return 1;
    }

    u32 bg  = display.rgb(10, 20, 30);
    u32 grn = display.rgb(0, 220, 110);
    u32 wht = display.rgb(255, 255, 255);

    // All drawing and get_pixel() operate strictly on RAM backbuf
    display.clear(bg);
    display.box(16, 16, w - 32, h - 32, grn);
    display.rect(32, 32, 240, 48, grn);
    display.text(44, 48, "RWQos v5.0 Kernel LFB Online!", wht);

    // Flushes dirty rows to LFB using _mm_stream_si128 + _mm_sfence()
    display.show();
    return 0;
}
```

Compile to an object file for linking with the RWQos C kernel:
```bash
# COFF Win64 (.obj) or ELF SysV64 (.o)
grg --native --freestanding --emit-obj kernel_gfx.obj kernel_gfx.grass
grg --native --freestanding --abi sysv64 --emit-obj kernel_gfx.o kernel_gfx.grass
```
