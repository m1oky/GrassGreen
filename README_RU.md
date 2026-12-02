[English](README.md) | [Русский](README_RU.md) · Документация: [docs/EN/](docs/EN/library.md) | [docs/RU/](docs/RU/library.md)

# GrassGreen (G&G) — Версия 5.0

GrassGreen — компилируемый язык программирования системного уровня с синтаксисом в стиле C++. Инструментарий (`grg` / `grassc`) включает виртуальную машину GrassVM (`-r`) с x86-64 JIT-компилятором, нативный бэкенд SSA GrassIR для сборки автономных `.exe` и Linux ELF64 (`--native`), генерацию объектных файлов COFF/ELF (`--emit-obj`) для гибридных ядер C/C++/NASM, конвейер создания ОС на голом железе (`--freestanding`, `--kernel`, `--multiboot`, `--iso`, `--sys`), высокоскоростную библиотеку пиксельного вывода и захвата экрана `!display!`, а также реактивный векторный GUI-стек (`!vd!`, `!vd+!`, `!vd++!` / `!interface!`).

Официальный сайт: [grassgreen.info](https://grassgreen.info)  
Репозиторий: [github.com/m1oky/GrassGreen](https://github.com/m1oky/GrassGreen)

---

## Главные нововведения GrassGreen v5.0 (Системный стек, C ABI и `!display!`)

- **1. Полноценный системный стек ([docs/RU/system_stack.md](docs/RU/system_stack.md)):**
  - **Прямой C/C++/NASM интероп:** `extern "C"` (включая вариативные функции `...` и внешние глобальные символы линковщика) и `export "C"` без искажения имён под Microsoft x64 (`win64`) и System V AMD64 (`sysv64`).
  - **Точное управление памятью:** `packed struct` (выравнивание 1 байт без паддинга), фиксированные целые типы (`u8`, `u16`, `u32`, `u64`, `i8`, `i16`, `i32`, `i64`, `usize`), типизированные указатели `ptr<T>` (приведения, разыменование, индексация, адресная арифметика) и квалификатор `volatile`.
  - **Генерация объектных файлов COFF и ELF:** `--native --freestanding --emit-obj` формирует `.obj` (COFF Win64) и `.o` (ELF SysV64) для прямой линковки в гибридных ядрах C + GrassGreen (например, **RWQos**).
  - **Переопределяемые `weak`-хуки ядра:** встроенные слабые реализации `alloc_page()` / `free_page(addr)` (выровненные 4 КБ страницы), `grass_alloc` / `grass_free` и `grass_multiboot_info` автоматически заменяются сильными определениями из C при линковке.
- **2. Интринсики x86-64 Bare-Metal и Multiboot2 LFB ([docs/RU/baremetal.md](docs/RU/baremetal.md)):**
  - **Интринсики CPU и портов (`!baremetal!` / `!asm!`):** `inb`/`outb`, `inw`/`outw`, `ind`/`outd`, `io_wait()`, `cli()`, `sti()`, `hlt()`, `nop()`, `pause()`, `read_cr0`/`write_cr0` .. `CR4`, `lgdt`, `lidt`, `ltr`, `invlpg`, `rdtsc()`, `cpuid(leaf, subleaf, out_ptr)` и инлайн-ассемблер `asm { ... }`.
  - **Загрузчик Multiboot 1 / Multiboot 2:** автоматический заголовок с тегом Linear Framebuffer `1024x768x32` и функциями доступа `mb_fb_addr()`, `mb_fb_width()`, `mb_fb_height()`, `mb_fb_pitch()`, `mb_fb_bpp()`, `mb_mem_kb()`.
- **3. Высокоскоростная библиотека `!display!` ([docs/RU/display.md](docs/RU/display.md)):**
  - Единое пространство имён `display.*` для `--native`, `-r` (VM) и `--freestanding` (ядро ОС).
  - Построчный SIMD/SSE2-конвейер, нулевые аллокации в кадре и битовый трекинг грязных строк (`dirty_bits`).
  - **Режим `--freestanding`:** `display.attach(lfb_addr, backbuf_addr, w, h, pitch)` с 128-битным потоковым сбросом `_mm_stream_si128` + `_mm_sfence()` в LFB и строгим запретом чтения MMIO (`get_pixel` читает только из RAM backbuffer).
  - **Нативные бэкенды хоста:** DXGI Desktop Duplication + кэшированный Win32 GDI `BitBlt` на Windows; динамическая загрузка X11 MIT-SHM (`dlopen`) + fallback на `/dev/fb0` на Linux.
  - Встроенный растровый шрифт 8×8 (`display.text`) с поддержкой UTF-8 ASCII и полной кириллицы.
- **4. Графический стек (`!vd!`, `!vd+!`, `!vd++!` / `!interface!`):**
  - Реактивный векторный GUI с `auto_size_display()`, `border-radius-app(r)`, `blur` / `backdrop_blur`, стилями шапок `header(...)`, вкладками `tab`, неблокирующими таймерами `every(ms)`, обработчиками `on_click`/`on_change` и синтезом звука `!audio!`.
- **5. Самохостинг и экосистема:**
  - Нативный SSA-компилятор `GrassIR` (`--native`), байт-кодная VM с `computed goto` и NaN-boxing (`-r`), JIT x86-64 (`--jit`), `!ffi!`, `!langgen!`, `!2DGraphics!`, `!gfx3d!`, `!physics!`, пакетный менеджер `gpm`, библиотека встраивания `libgrassvm`, расширения для VS Code и Visual Studio.

---

## Сборка компилятора

### Windows (`fast_build.py` или `build.bat`)

Требуется компилятор C++20 (`g++` MinGW-w64 или MSVC `cl.exe`) и Python 3 (опционально, используется для параллельной сборки):

```cmd
:: Рекомендуемый способ: запускает tools/fast_build.py при наличии Python или собирает через cl.exe / g++
build.bat

:: Или прямой запуск параллельного сборщика
python tools/fast_build.py
```

Сборка создаёт `bin\grassc.exe`, `bin\grg.exe`, `bin\gpm.exe` и `bin\grassvm.dll` / `bin\grassvm.lib`.

### Linux (`build.sh` или `install.sh`)

```bash
# Локальная сборка в каталог bin/
chmod +x build.sh
./build.sh

# Полная установка в систему (Arch, Ubuntu, Debian, Fedora и др.)
chmod +x install.sh
./install.sh
```

---

## Быстрый старт и режимы запуска

Создайте файл `hello.grass`:

```grass
!GrassGreen!

int main() {
    gout << "Привет из GrassGreen v5.0!" << endl;
    return 0;
}
```

### 1. Запуск в виртуальной машине GrassVM (`-r`)
```bash
grg -r hello.grass
```

### 2. Нативная компиляция в исполняемый файл (`--native`)
```bash
# Windows PE32+ (.exe) или Linux ELF64
grg --native hello.grass -o hello.exe -r
grg --native --target=linux hello.grass -o hello
```

### 3. Сборка автономного ядра и загрузочного ISO (`--freestanding`, `--kernel`, `--iso`)
```bash
# Бинарное ядро Multiboot 1/2 (.bin) и запуск в QEMU
grg --kernel --multiboot kernel.grass -o kernel.bin
qemu-system-x86_64 -kernel kernel.bin -serial stdio

# Загрузочный ISO-образ (El Torito No-Emulation)
grg --iso kernel.grass -o os.iso
qemu-system-x86_64 -cdrom os.iso
```

### 4. Гибридный объектный модуль для ядра на C + GrassGreen (`--freestanding --emit-obj`)
```bash
# COFF Win64 (.obj) или ELF SysV64 (.o)
grg --native --freestanding --abi win64 --emit-obj kernel_mod.obj kernel_mod.grass
grg --native --freestanding --abi sysv64 --emit-obj kernel_mod.o kernel_mod.grass
```

---

## Основные стандартные библиотеки

| Директива | Назначение | Документация |
| :--- | :--- | :--- |
| `!GrassGreen!` | Базовый язык, `u8`–`u64`/`i8`–`i64`/`usize`/`ptr<T>`, `struct`/`packed struct`, `gout`/`gin` | [docs/RU/main.md](docs/RU/main.md) |
| `!display!` | Быстрый вывод графики SIMD/SSE2, `display.attach` для LFB, `display.grab` захват экрана | [docs/RU/display.md](docs/RU/display.md) |
| `!baremetal!` | VGA/TUI, RamFS/VFS, Multiboot2 LFB (`mb_fb_*`), `alloc_page`/`free_page` | [docs/RU/baremetal.md](docs/RU/baremetal.md) |
| `!asm!` / `!mmio!` | Инлайн-ассемблер `asm { ... }`, x86-64 интринсики CPU/портов, MMIO, барьеры, `volatile` | [docs/RU/system_stack.md](docs/RU/system_stack.md) |
| `!interface!` (`!vd!`/`!vd+!`/`!vd++!`) | Реактивный векторный GUI-движок, `blur`, `every(ms)`, вкладки, звук | [docs/RU/interface.md](docs/RU/interface.md) |
| `!2DGraphics!` / `!gfx3d!` / `!physics!` | 2D-спрайты и частицы, 3D-растеризатор, физика XPBD | [docs/RU/library.md](docs/RU/library.md) |
| `!audio!` / `!keyboard!` / `!hardware!` | Синтез волн и воспроизведение WAV/MP3, клавиатура PS/2, телеметрия CPU/RAM/GPU/PCI | [docs/RU/library.md](docs/RU/library.md) |
| `!ffi!` / `!langgen!` / `!GrassWeb!` | Динамический FFI, движок создания языков DSL, веб-транслятор HTML5/CSS3/JS | [docs/RU/library.md](docs/RU/library.md) |

Полный каталог документации на русском: [docs/RU/library.md](docs/RU/library.md) (на английском: [docs/EN/library.md](docs/EN/library.md)).

---

## Поддержка в IDE

- **Расширение для VS Code:** находится в `.vscode/extension/` (подсветка синтаксиса, сниппеты, иконки и горячие клавиши сборки).
- **Расширение для Visual Studio 2022/2026:** находится в `GrassGreen-VS/` (`F5`, `Ctrl+F5`, `Ctrl+Shift+B`, автодополнение с учётом подключённых модулей).
