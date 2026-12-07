[English](README.md) | [Русский](README_RU.md) · Documentation: [docs/EN/](docs/EN/library.md) | [docs/RU/](docs/RU/library.md)

# GrassGreen (G&G) — Version 5.1.0

GrassGreen is a compiled systems programming language with C++-like syntax and a self-contained toolchain (`grassc` / `grg`, no LLVM or external assembler dependencies). From a single `.grass` source file, the compiler targets:

- **GrassVM (`-r`) & x86-64 JIT (`--jit`):** computed-goto bytecode VM with 64-bit NaN-boxing, `libgrassvm` C API (`grassvm.dll`), and x86-64 SSE2 loop JIT.
- **Native AOT (`--native`):** SSA `GrassIR` optimizer, linear-scan register allocator, and direct PE32+ (`.exe`, `.dll`) / ELF64 (executable, `.so`) / COFF (`.obj`) / ELF (`.o`) emission.
- **C & C++ ABI Interop:** `extern "C"` / `export "C"`, `extern "C++"` / `export "C++"` with `--cpp-abi <msvc|mingw|itanium>`, class layout/vtables/sret lowering, and `--shared` (`--dll` / `--so`).
- **Bare-Metal & OS Images:** `--freestanding`, `--kernel`, `--multiboot`, `--iso`, `--sys`, inline `asm { ... }`, x86-64 CPU/port intrinsics, and Multiboot 1/2 LFB.
- **Graphics & UI (`!vd++!` / `!interface!`, `!display!`):** GPU-accelerated (`Direct3D 11`, `OpenGL 3.3+`) and `Software FB` vector compositor, 11 glass materials, 2.5D/3D scenes, custom SFNT fonts, and the `--gui-located` layout editor.

Repository: [github.com/m1oky/GrassGreen](https://github.com/m1oky/GrassGreen) · Website: [grassgreen.info](https://grassgreen.info)

---

## Compiler Architecture & Execution Modes

| Component | Role |
| :--- | :--- |
| `grassc` / `grg` | CLI driver, lexer/parser, semantic analyzer (`GrassSema`), bytecode compiler, standalone `.exe` packer. |
| `grassvm` (`grassvm.dll` / `.lib`) | Bytecode interpreter (`-r`), optimizer (`-O2` / `-O3`), x86-64 JIT (`--jit`), FFI (`!ffi!`), and embeddable C API. |
| Native SSA Backend (`--native`) | `GrassASTLowerer` -> SSA `GrassIR` -> optimization passes (inlining, LICM, unrolling, SSE2/AVX2 vectorization) -> `GrassX86Encoder` -> `GrassObjWriter` (PE/COFF) / `GrassElfWriter` (ELF64). |
| C/C++ ABI Bridge (`--cpp-abi`) | `calling_conv`, `layout`, `itanium_mangler`, `msvc_mangler` (`third_party/cppabi-kit` + `cpp_abi_bridge`). Supports `msvc`, `mingw`, and `itanium` ABIs. |

### CLI Usage

```bash
# Syntax & semantic check only
grg --check app.grass

# Compile to bytecode (.grassc) or run in GrassVM
grg -c app.grass -o app.grassc
grg -r app.grass

# Native AOT executable (Windows PE32+ / Linux ELF64)
grg --native app.grass -o app.exe
grg --native --target=linux app.grass -o app

# Shared libraries (.dll / .so) with C or C++ ABI exports
grg --native --shared --cpp-abi mingw lib.grass -o lib.dll
grg --native --so --target=linux --cpp-abi itanium lib.grass -o lib.so

# Object modules for C/C++ kernels (--freestanding --emit-obj)
grg --native --freestanding --abi win64 --emit-obj mod.obj mod.grass
grg --native --freestanding --abi sysv64 --emit-obj mod.o mod.grass

# Bare-metal kernel (.bin) & bootable ISO
grg --kernel --multiboot kernel.grass -o kernel.bin
grg --iso kernel.grass -o os.iso
```

### C++ ABI (`extern "C++"` / `export "C++"`)

```grass
extern "C++" {
    namespace Engine::Audio {
        int mix_values(const int& a, int& b, int&& out_val);
        class Synth {
        public:
            Synth(int sr);
            virtual ~Synth();
            virtual int eval(int x) const;
        };
    }
}

export "C++" {
    namespace Engine::Math {
        int add_ref(const int& a, int b) {
            return a + b;
        }
    }
}
```

---

## Graphics Engine `!vd++!` (`!interface!`)

`!vd++!` renders rounded SDF primitives, gradients, shadows, 2.5D perspective panels, 3D scenes (`scene3d`), and backdrop glass materials across three backends:

- **Windows:** `Direct3D 11` + DirectComposition (`GpuVdppRenderer`), with GDI+ fallback (`CpuLegacyRenderer`).
- **Linux:** `OpenGL 3.3+` (dynamic GLX/EGL), with X11 software fallback.
- **Freestanding / Headless:** `Software FB` (`GrassHAL::g_software_fb`, `CpuLegacyRenderer`).

### 11 Glass Materials

| # | Material | Preset (`glass-preset`) | Key Parameters & Defaults |
| :--- | :--- | :--- | :--- |
| 1 | **Frosted** | `"frosted"` | Dual Kawase blur (`18 px`, 3–4 passes), tint `#181E2C` @ `0.35`, inner highlight `0.30`, noise `0.02`. |
| 2 | **Acrylic** | `"acrylic"` | Blur `28 px`, luminosity equalization `0.25`, tint `0.42`, 1×1 screen-space micro-noise `0.045`. |
| 3 | **Mica** | `"mica"` | Heavy blur `40 px`, luminosity `0.55`, tint `0.58`, cached static backdrop (`invalidate_mica_cache`). |
| 4 | **Smoked** | `"smoked"` | Tight blur `6 px`, dark tint `#090D12` @ `0.62`, vibrancy `1.15`, specular bevel `0.85`. |
| 5 | **Liquid** | `"liquid"` (`liquid;`) | Blur `8 px`, low tint `0.08`, edge refraction `0.35` (`18 px` bevel), chromatic dispersion `0.022`, cursor specular `0.75`. |
| 6 | **Fluted** | `"fluted"` | Cylindrical wave UV distortion (`flute-frequency` `22`, `flute-amplitude` `0.45`, `flute-angle` `0`), ridge specular `0.65`. |
| 7 | **Prism** | `"prism"` | Blur `4 px`, bevel `22 px`, strong RGB dispersion `0.045`, refraction `0.42`, cursor iridescence `0.85`. |
| 8 | **Frostbite** | `"frostbite"` | Blur `16 px`, Voronoi edge frost (`#D8F1FF` @ `0.24`), cursor thaw zone (`thaw-radius` `95 px`). |
| 9 | **CRT / Scanline** | `"crt"` (`"scanline"`) | Barrel distortion (`crt-curvature` `0.18`), horizontal scanlines, RGB aperture grille, corner vignette. |
| 10 | **Hex-Mesh** | `"hex-mesh"` | Screen-space hexagonal grid (`hex-scale` `16 px`) illuminated near cursor (`specular` `0.85`). |
| 11 | **Depth-Layered** | `"depth-layered"` | Dual-layer backdrop with cursor parallax shift (`parallax-depth` `14 px`), inner bevel, border `1.2 px`. |

### DSL & Runtime API Example

```grass
!GrassGreen!
!vd++!

int main() {
    load_font("Inter", "assets/Inter-Regular.ttf");

    window {
        size(960, 600);
        title("GrassGreen !vd++!");
        bg(#090D16);
        header("glass");
        border-radius-app(16);
        font("Inter");

        panel(main_card) {
            size(480, 320);
            align(center);
            corner-radius(20);
            glass-preset("liquid");
            blur-radius(8);
            glass-refraction(0.36, 18);
            glass-dispersion(0.024);
            glass-specular(0.90);

            label(lbl_title) {
                window-ob(24, 24);
                size(432, 32);
                font-file("assets/Inter-Bold.ttf");
                font-size(20);
                name("Liquid Glass");
            }

            button(btn_toggle) {
                window-ob(24, 248);
                size(200, 42);
                corner-radius(12);
                name("Update Blur");
                on_click {
                    set_glass_blur("main_card", 16.0);
                    set_glass_refraction("main_card", 0.44, 22.0);
                }
            }
        }
    }
    return 0;
}
```

- **Layout & Resize:** Root containers with `align(center)` (or `center-x` / `center-y`) stay centered in the client area `(win_w - w) / 2, (win_h - h) / 2` across resizes, while child elements scale proportionally.
- **Custom Fonts:** `load_font(alias, path)` and `font-file("path/to/font.ttf")` load `.ttf`/`.otf`/`.ttc` (SFNT) fonts resolved relative to CWD, the `.grass` source directory, or the executable directory.
- **Runtime Glass Setters:** `set_glass`, `set_glass_style`, `set_glass_blur`, `set_glass_tint`, `set_glass_border`, `set_glass_highlight`, `set_glass_noise`, `set_glass_luminosity`, `set_glass_refraction`, `set_glass_dispersion`, `set_glass_specular`, `set_glass_flute`, `invalidate_mica_cache`.

### Visual Layout Editor (`grg --gui-located`)

Launch any GUI script or native executable with `--gui-located` to inspect and edit layout live:

```bash
grg --gui-located -r examples/demo_vdpp_frosted_glass.grass
```

- **Select & Move:** Click and drag any widget or container (children move with their container; `Alt + Click` passes through to normal widget interaction).
- **Resize:** Drag any of the 8 handles (4 corners + 4 edges).
- **Grid & Snap:** Hold `Shift` while dragging/resizing to snap to the 8 px grid and sibling alignment guides; use `Arrow` keys for 1 px nudging (`Shift + Arrow` for 10 px).
- **Z-Order:** `[` and `]` decrement/increment `z-index` (or `depth` on 2.5D elements).
- **Export & Save:** `Ctrl+C` (`Ctrl+Shift+C` for all elements) copies generated GrassGreen UI DSL markup to the clipboard; `Ctrl+S` patches `window-ob`, `size`, `z-index`, and `depth` in the source `.grass` file (creating a `.bak` backup).

---

## Building, Tests & Examples

### Build Toolchain (Windows)

Requires MinGW-w64 `g++` (C++20) and Python 3 (or MSVC `cl.exe` via `build.bat`):

```cmd
python tools/fast_build.py
```

Outputs `bin\grassc.exe`, `bin\grg.exe`, `bin\gpm.exe`, `bin\grassvm.dll`, and `bin\grassvm.lib`.

### Build Toolchain (Linux)

```bash
chmod +x build.sh && ./build.sh
```

### Running Tests & Examples

```cmd
:: Unit tests (compile with g++ -std=c++20 -Isrc -Iinclude if needed)
tests\test_vdpp_glass.exe
tests\test_gui_located.exe

:: Verify example compilation without launching GUI windows
bin\grg.exe --check examples\demo_vdpp_frosted_glass.grass
bin\grg.exe -c examples\demo_vdpp_liquid_glass.grass -o build_tmp.grassc
bin\grg.exe --native examples\demo_vdpp_glass_pack1.grass -o build_tmp.exe

:: Run an interactive GUI demo
bin\grg.exe -r examples\demo_vdpp_liquid_glass.grass
```

---

## Documentation Index

| Topic | English | Russian |
| :--- | :--- | :--- |
| Standard Library Catalog | [docs/EN/library.md](docs/EN/library.md) | [docs/RU/library.md](docs/RU/library.md) |
| Reactive GUI (`!vd++!` / `!interface!`) | [docs/EN/interface.md](docs/EN/interface.md) | [docs/RU/interface.md](docs/RU/interface.md) |
| Systems Stack (`extern "C"` / `"C++"`, `packed struct`) | [docs/EN/system_stack.md](docs/EN/system_stack.md) | [docs/RU/system_stack.md](docs/RU/system_stack.md) |
| High-Speed Display (`!display!`) | [docs/EN/display.md](docs/EN/display.md) | [docs/RU/display.md](docs/RU/display.md) |
| Bare-Metal & OS Dev (`!baremetal!`) | [docs/EN/baremetal.md](docs/EN/baremetal.md) | [docs/RU/baremetal.md](docs/RU/baremetal.md) |
| Compiler Internals | — | [ARCHITECTURE.md](ARCHITECTURE.md) |
