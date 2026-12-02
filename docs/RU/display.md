# Библиотека `!display!` — Высокоскоростной вывод графики и захват экрана (v5.0)

Библиотека **`!display!`** (пространство имён `display`) — это высокоскоростной движок прямого пиксельного вывода и захвата экрана в GrassGreen v5.0 с нулевыми аллокациями в кадре, построчным SIMD/SSE2-конвейером и единым API для всех режимов исполнения:

- **`--native`** — нативные исполняемые файлы (`.exe` / ELF) через кэшированный Win32 GDI `BitBlt` + DXGI Desktop Duplication на Windows или X11 MIT-SHM (`dlopen`) + `/dev/fb0` на Linux.
- **`-r` (GrassVM)** — быстрое исполнение в виртуальной машине с прямым пробросом вызовов `display.*` в нативный движок `GrassDisplay`.
- **`--freestanding`** — работа на голом железе и в ядре ОС **RWQos** (через `display.attach(...)` с 128-битным SSE2 streaming-сбросом в Linear Framebuffer и запретом чтения MMIO).

---

## Подключение библиотеки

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

> **Примечание для `--freestanding`:** в автономном режиме ядра ОС директива `!GrassGreen!` не обязательна — достаточно `!display!` (и при необходимости `!baremetal!`). Вся графика в этом режиме привязывается к физическому LFB и RAM backbuffer через `display.attach(...)`.

---

## 1. Полная таблица функций пространства имён `display`

Цвета упаковываются в 32-битный формат `0xAARRGGBB` (32 bpp).

| Функция | Типы параметров | Возвращает | Описание |
| :--- | :--- | :--- | :--- |
| `display.init(w, h, title)` | `int w, int h, string title` | `bool` | Создаёт графическое окно размером `w × h` с заголовком `title` (в `--native` и `-r`). В `--freestanding` проверяет, что backbuffer уже привязан через `display.attach()`. |
| `display.attach(lfb_addr, backbuf_addr, w, h, pitch)` | `ptr<void> lfb_addr, ptr<void> backbuf_addr, int w, int h, int pitch` | `bool` | Привязывает физический Linear Framebuffer (`lfb_addr`) и буфер в оперативной памяти (`backbuf_addr`) с разрешением `w × h` и шагом строки `pitch` (байт/строка). |
| `display.width()` | `—` | `int` | Возвращает текущую ширину активного холста/экрана в пикселях. |
| `display.height()` | `—` | `int` | Возвращает текущую высоту активного холста/экрана в пикселях. |
| `display.rgb(r, g, b)` | `int r, int g, int b` | `int` (`u32`) | Упаковывает компоненты `r, g, b` (`0..255`) в непрозрачный цвет `0xFFRRGGBB`. |
| `display.rgba(r, g, b, a)` | `int r, int g, b, int a` | `int` (`u32`) | Упаковывает компоненты `r, g, b, a` (`0..255`) в 32-битный цвет `0xAARRGGBB`. |
| `display.clear(color)` | `int color` | `void` | Мгновенно заливает весь RAM backbuffer цветом `color` с использованием SSE2/64-битного конвейера и помечает весь экран грязным. |
| `display.pixel(x, y, color)` | `int x, int y, int color` | `void` | Безопасно (с проверкой границ) устанавливает пиксель `(x, y)` в `backbuf` и отмечает строку `y` в `dirty_bits`. |
| `display.get_pixel(x, y)` | `int x, int y` | `int` (`u32`) | Читает 32-битный цвет пикселя `(x, y)` **строго из кэшированного RAM backbuffer** (никогда не читает MMIO LFB). При выходе за границы возвращает `0`. |
| `display.rect(x, y, w, h, color)` | `int x, int y, int w, int h, int color` | `void` | Рисует закрашенный прямоугольник размером `w × h` в `(x, y)` с автоматическим клиппингом и SSE2-заливкой строк. |
| `display.box(x, y, w, h, color)` | `int x, int y, int w, int h, int color` | `void` | Рисует контур (рамку толщиной 1 пиксель) прямоугольника размером `w × h` в `(x, y)`. |
| `display.line(x1, y1, x2, y2, color)` | `int x1, int y1, int x2, int y2, int color` | `void` | Рисует линию от `(x1, y1)` до `(x2, y2)` (быстрые горизонтальные/вертикальные проходы + алгоритм Брезенхема). |
| `display.text(x, y, str, color)` | `int x, int y, string str, int color` | `void` | Выводит UTF-8 строку встроенным растровым шрифтом **8×8** (поддержка **ASCII** `0x20..0x7E` и **кириллицы** `А-Я`, `а-я`, `Ё`, `ё`, а также `\n`, `\r`, `\t`). |
| `display.blit(src_ptr, x, y, w, h)` | `ptr<void> src_ptr, int x, int y, int w, int h` | `void` (`bool` в C-ABI) | Быстро копирует 32-битный буфер изображения `src_ptr` размером `w × h` в позицию `(x, y)` backbuffer с отсечением по границам экрана. |
| `display.grab(dst_ptr, x, y, w, h)` | `ptr<void> dst_ptr, int x, int y, int w, int h` | `bool` | Захватывает область `w × h` из `(x, y)` в буфер `dst_ptr`. Если окно инициализировано — читает из `backbuf`; если окно не открыто — захватывает область **рабочего стола** (скриншот). |
| `display.copy(src_x, src_y, dst_x, dst_y, w, h)` | `int src_x, int src_y, int dst_x, int dst_y, int w, int h` | `void` | Внутриэкранный перенос прямоугольной области (с корректной поддержкой **перекрывающихся** областей, например для скроллинга терминала/консоли). |
| `display.show()` | `—` | `void` | Отправляет накопленные грязные строки (`dirty_bits`) на экран (в LFB / окно ОС), обрабатывает события окна и сбрасывает маску грязных строк. |
| `display.show_rect(x, y, w, h)` | `int x, int y, int w, int h` | `void` | Принудительно выводит на экран только указанный прямоугольник `(x, y, w, h)` без ожидания полного кадра. |
| `display.open()` | `—` | `bool` | Проверяет, активно ли окно/дисплей (прокачивает сообщения ОС Win32 / X11; в `--freestanding` возвращает `true`). |
| `display.close()` | `—` | `void` | Закрывает окно, освобождает платформенные ресурсы (DXGI/GDI/X11/SHM/`/dev/fb0`) и сбрасывает состояние дисплея. |

---

## 2. Архитектура высокоскоростных конвейеров v5.0

Движок `GrassDisplay` спроектирован для работы на 60+ FPS и в ядрах ОС с нулевыми накладными расходами:

1. **Построчные SIMD / SSE2 операции (`fast_fill_u32`, `fast_copy_u32`, `fast_move_u32`):**
   - Заливка, копирование и сдвиг перекрывающихся строк выполняются 128-битными SSE2-инструкциями (`_mm_load_si128` / `_mm_loadu_si128` / `_mm_store_si128`) по 4 и 16 пикселей за итерацию с выравниванием по 16 байт (и 64-битным fallback без зависимостей от CRT).
2. **Нулевые аллокации в кадре (Zero Per-Frame Allocations):**
   - После `display.init()` или `display.attach()` все буферы переиспользуются. Отрисовка примитивов, текста, скроллинг и презентация кадра не вызывают `malloc`/`free`.
3. **Трекинг грязных строк (`dirty_bits` + bounding box):**
   - Состояние хранит минимальный ограничивающий прямоугольник (`dirty_x0..dirty_x1`, `dirty_y0..dirty_y1`) и битовую маску строк `uint64_t dirty_bits[128]` (до `8192` строк без единой аллокации).
   - `display.show()` отправляет в видеопамять только изменённые строки.
4. **Режим `--freestanding` (128-битный SSE2 streaming-сброс и запрет чтения MMIO):**
   - Все чтения (`get_pixel`, `grab`, `copy`) выполняются **строго из кэшированного RAM backbuffer**. Чтение из MMIO Linear Framebuffer полностью исключено, что предотвращает многократное падение производительности на шине PCIe/VGA.
   - Презентация кадра (`show`, `show_rect`) использует некэшируемую потоковую запись `_mm_stream_si128` в `lfb_addr` с финальным барьером `_mm_sfence()`.
5. **Нативные бэкенды хост-ОС:**
   - **Windows:** кэшированный `CreateDIBSection` + `BitBlt` для вывода окна; для захвата экрана `display.grab()` используется **DXGI Desktop Duplication** (`d3d11.dll` / `IDXGIOutputDuplication`) с автоматическим fallback на кэшированный GDI `BitBlt`.
   - **Linux:** динамическая загрузка `libX11.so.6` и `libXext.so.6` через `dlopen` (нулевая зависимость на этапе линковки) с zero-copy **X11 MIT-SHM** (`XShmPutImage` / `XShmGetImage`), fallback на обычный `XImage` и автоматический fallback на прямой `mmap` устройства **`/dev/fb0`** при отсутствии `DISPLAY`.

---

## 3. Практические примеры

### Пример 1. Графическое окно на ПК (`--native` или `-r`)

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
        display.text(24, 30, "GrassGreen v5.0 !display! Привет мир!", wht);
        display.show();

        x = (x + 4) % (W - 160);
        sleep_ms(16);
    }

    display.close();
    return 0;
}
```

Запуск:
```bash
# В виртуальной машине GrassVM
grg -r window_demo.grass

# Или компиляция в нативный .exe
grg --native window_demo.grass -o window_demo.exe -r
```

---

### Пример 2. Захват области экрана / скриншот (`display.grab`)

Если вызвать `display.grab()` **до** `display.init()`, движок захватывает пиксели напрямую с рабочего стола (DXGI / GDI на Windows, X11 MIT-SHM / `/dev/fb0` на Linux):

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

    // Захват левого верхнего угла рабочего стола (0, 0, 320, 200)
    if (!display.grab(shot, 0, 0, cap_w, cap_h)) {
        gout << "Не удалось захватить рабочий стол" << endl;
        free(shot);
        return 2;
    }

    // Отобразим захваченный фрагмент в окне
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

### Пример 3. Вывод графики в голой ОС RWQos (`--freestanding` + `display.attach`)

В автономном ядре ОС параметры видеорежима получаются из Multiboot2 через `!baremetal!` (`mb_fb_addr()`, `mb_fb_width()`, `mb_fb_height()`, `mb_fb_pitch()`), а буфер кадра размещается в RAM и привязывается к LFB через `display.attach()`:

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

    // Вся отрисовка и get_pixel работают с RAM backbuf
    display.clear(bg);
    display.box(16, 16, w - 32, h - 32, grn);
    display.rect(32, 32, 240, 48, grn);
    display.text(44, 48, "RWQos v5.0 Kernel LFB Online!", wht);

    // Частичный сброс прямоугольника и полный сброс изменённых строк через _mm_stream_si128 + _mm_sfence()
    display.show();
    return 0;
}
```

Сборка объектного файла под ядро ОС:
```bash
# COFF Win64 (.obj) или ELF SysV64 (.o) для линковки с C-ядром RWQos
grg --native --freestanding --emit-obj kernel_gfx.obj kernel_gfx.grass
grg --native --freestanding --abi sysv64 --emit-obj kernel_gfx.o kernel_gfx.grass
```
