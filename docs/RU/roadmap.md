# Архитектурный роадмап GrassGreen (v4.0 → v5.0)

> **Статус:** Реализовано в релизе **GrassGreen v5.0**  
> **Официальный домен:** `grassgreen.info`  
> **Репозиторий:** `github.com/m1oky/GrassGreen`  
> **Эволюция:** Переход от байт-кодной Stack VM (v4.x) к полноценному нативному компилятору системного уровня v5.0 с SSA IR, генерацией COFF/ELF-объектных файлов, прямым C/C++/NASM ABI, x86-64 bare-metal интринсиками и высокоскоростным графическим стеком `!display!`.

---

## 1. Архитектура ядра и рантайм (v4.x + v5.0 Native Backend)

- [x] **Режим Freestanding и PAL (`GrassHAL`):** полная независимость от `libc`/`libc++` при сборке ядер и автономных систем.
- [x] **Arena Allocator & NaN-Boxing VM (`-r`):** табличная диспетчеризация (`computed goto`), 64-битные значения NaN-boxing, встроенный x86-64 JIT для горячих циклов (`--jit` / `-O3`).
- [x] **Нативный компилятор SSA GrassIR (`--native`):**
  - Собственный SSA IR (`GrassIR`, `Mem2Reg`), оптимизационные проходы (`GrassIROptPasses`, `GrassAdvancedOpt`), линейный сканер регистров под Win64 и SysV64.
  - Прямой энкодер инструкций x86-64 (`GrassX86Encoder`) и генерация PE32+ (`.exe`), ELF64 (Linux), COFF (`.obj`), ELF (`.o`) и плоских бинарников (`.bin`) без внешних ассемблеров.
- [x] **Многопоточность (`!thread!`):** системные потоки (`thread`, `async`), мьютексы и синхронизация.

---

## 2. Системный стек и гибридная разработка ОС (новое в v5.0)

- [x] **Прямой C / C++ / NASM интероп (`extern "C"` и `export "C"`):**
  - Импорт внешних функций (включая вариативные `...`) и внешних глобальных символов.
  - Экспорт неискажённых символов C ABI (`win64`, `sysv64`, `cdecl32`, `baremetal64`).
- [x] **Точное размещение в памяти:**
  - `packed struct` (выравнивание 1 байт без паддинга), фиксированные типы (`u8`..`u64`, `i8`..`i64`, `usize`), типизированные указатели `ptr<T>` и квалификатор `volatile`.
- [x] **Полный набор x86-64 интринсиков ядра (`!baremetal!` / `!asm!`):**
  - Port I/O (`inb`/`outb`, `inw`/`outw`, `ind`/`outd`, `io_wait`), прерывания и управление CPU (`cli`, `sti`, `hlt`, `nop`, `pause`), управляющие регистры (`read_cr0`/`write_cr0` .. `CR4`), таблицы (`lgdt`, `lidt`, `ltr`), `invlpg`, `rdtsc`, `cpuid`, инлайн-ассемблер `asm { ... }`.
- [x] **Multiboot 1 / Multiboot 2 LFB и слабые аллокаторы ядра:**
  - Автоматический заголовок Multiboot2 с тегом framebuffer `1024x768x32` и функциями `mb_fb_addr()`, `mb_fb_width()`, `mb_fb_height()`, `mb_fb_pitch()`, `mb_fb_bpp()`, `mb_mem_kb()`.
  - Переопределяемые в C `weak`-аллокаторы `alloc_page()` / `free_page(addr)` (4 КБ) и `grass_alloc` / `grass_free`.
  - Подробнее: [system_stack.md](system_stack.md) и [baremetal.md](baremetal.md).

---

## 3. Графический стек v5.0 (`!display!`, `!vd!`, `!vd+!`, `!vd++!`)

- [x] **Высокоскоростная библиотека [`!display!`](display.md):**
  - Построчный SIMD/SSE2-конвейер, нулевые аллокации в кадре, битовый трекинг грязных строк (`dirty_bits`).
  - В `--freestanding` (RWQos): 128-битный streaming-сброс `_mm_stream_si128` + `_mm_sfence()` в LFB с полным запретом чтения MMIO (`get_pixel` читает только RAM backbuffer).
  - Нативные бэкенды хоста: DXGI Desktop Duplication / кэшированный GDI `BitBlt` на Windows; X11 MIT-SHM (`dlopen`) + `/dev/fb0` на Linux.
  - Встроенный 8×8 растровый шрифт ASCII + кириллица.
- [x] **Векторный GUI-стек (`!interface!`, `!vd!`, `!vd+!`, `!vd++!`):** реактивные виджеты, размытие `blur`/`backdrop_blur`, таймеры `every(ms)` и 2.5D/3D-сцены.

---

## 4. Фирменный ввод-вывод, оптимизация и экосистема

- [x] **Потоковый I/O:** `gout << ... << endl;` и `gin >> var;` через прямые системные вызовы Win32 / Linux и PS/2 на голом железе.
- [x] **Модульность и DSL:** `import` с `#pragma once`, `!langgen!`, `!ffi!`, `!GrassWeb!`, пакетный менеджер `gpm`.
- [x] **Инструментарий:** `grg` / `grassc` (с флагами `-r`, `--native`, `--freestanding`, `--emit-obj`, `--kernel`, `--multiboot`, `--iso`, `--sys`), установщик `setup.exe` и расширение VS Code / Visual Studio.
