# Список стандартных библиотек GrassGreen v5.1.0

Ниже приведён каталог стандартных библиотек и системных модулей GrassGreen v5.1.0. Спецификация низкоуровневого стека (`extern "C"` / `"C++"`, `export "C"` / `"C++"`, `packed struct`, `ptr<T>`, `usize`, x86-64 интринсики) вынесена в [system_stack.md](system_stack.md).

| № | Директива | Назначение | Документация |
| :--- | :--- | :--- | :--- |
| 1 | `!GrassGreen!` | Главная библиотека ядра. Базовые типы (`u8`–`u64`, `i8`–`i64`, `usize`, `ptr<T>`), потоковый ввод-вывод `gout`/`gin`, структуры `struct`/`packed struct`, строки и управление потоком исполнения. | [main.md](main.md) |
| 2 | `!display!` | **Новое в v5.0:** высокоскоростной прямой вывод графики и захват экрана с нулевыми аллокациями в кадре, SIMD/SSE2-конвейером, трекингом `dirty_bits`, DXGI/GDI (Windows), X11 MIT-SHM / `/dev/fb0` (Linux) и 128-битным streaming-сбросом в LFB для ОС RWQos (`--freestanding`). | [display.md](display.md) |
| 3 | `!interface!` (алиасы `!vd!`, `!vd+!`, `!vd++!`) | Векторный GUI-движок (Direct3D 11, OpenGL 3.3+, Software FB): 11 стеклянных материалов, кастомные SFNT-шрифты (`load_font` / `font-file`), центрирование `align(center)`, 2.5D/3D-сцены, таймеры `every(ms)` и редактор `--gui-located`. | [interface.md](interface.md) |
| 4 | `!baremetal!` (алиасы `!bm!`, `!kernel!`, `!BareMetal!`, `!vd+!`, `!vd!`) | Окружение голого железа и ОС RWQos: палитра VGA/HEX, защита `not_clear`, `read_key()`, TUI-виджеты, `reboot`/`poweroff`, RamFS/VFS (`virtual_struct`), доступ к Multiboot 1/2 (`mb_fb_*`, `mb_mem_kb`), слабый страничный аллокатор `alloc_page`/`free_page` и x86-64 интринсики. | [baremetal.md](baremetal.md) |
| 5 | `!asm!` | Встроенный ассемблер ядра (`asm { ... }`, `asm("...")`, x86-64 инструкции, системные регистры `CR0`–`CR4`, таблицы `lgdt`/`lidt`/`ltr`, `invlpg`, `rdtsc`, `cpuid`, порты и прерывания `cli`/`sti`/`hlt`). | [asm.md](asm.md) |
| 6 | `!mmio!` (алиасы `!io!`, `!hw!`) | Прямой доступ к физической памяти (`mmio_read8/16/32/64`, `mmio_write8/16/32/64`), порты ввода-вывода x86 (`inb`/`inw`/`ind`/`outb`/`outw`/`outd`), барьеры памяти и `volatile`. | [mmio.md](mmio.md) |
| 7 | `!keyboard!` (алиасы `!kbd!`, `!ps2!`, `!PS2Keyboard!`) | Библиотека контроллера клавиатуры PS/2: опрос портов `0x60`/`0x64`, чтение скан-кодов, модификаторы, ввод строк с Backspace. | [keyboard.md](keyboard.md) |
| 8 | `!hardware!` (алиасы `!hw!`, `!sysinfo!`, `!device!`) | Аппаратный опрос ПК: процессор (CPUID, ядра, частоты, кэш), RAM (объем, скорость, DMI), диски, сеть, GPU, материнская плата, BIOS и шина PCI. | [hardware.md](hardware.md) |
| 9 | `!database!` | Движок базы данных GSE (файлы `.gdb`, таблицы, ключ-значение, хэширование и шифрование). | [gdb.md](gdb.md) |
| 10 | `!FastMath!` | Быстрая вычислительная математика (тригонометрия, интерполяция `lerp`, модуль, округления). | [fastmath.md](fastmath.md) |
| 11 | `!CoreMath!` | Математика повышенной точности, криптография (`sha256`, `pow_mod`, `crypto_rand`) и квантовый симулятор. | [coremath.md](coremath.md) |
| 12 | `!math3d!` | 3D-математика и линейная алгебра (`Vec3`, матрицы 4×4 `m4_*`). | [math3d.md](math3d.md) |
| 13 | `!gfx3d!` | 3D-графика, меши, камеры, освещение, загрузка `.obj` и привязка кадрового буфера для Bare-Metal. | [gfx3d.md](gfx3d.md) |
| 14 | `!physics!` | Позиционная физика реального времени (XPBD): твёрдые тела, ткань, связи, импульсы и raycast. | [physics.md](physics.md) |
| 15 | `!2DGraphics!` (алиасы `!2d!`, `!gfx2d!`) | Кроссплатформенный 2D-движок: спрайты, анимация кадров, 2D-камера, частицы и привязка framebuffer. | [2DGraphics.md](2DGraphics.md) |
| 16 | `!audio!` | Нативный аудио-движок: процедурный синтез волн (`sine`, `square`, `triangle`, `sawtooth`), тоны и воспроизведение аудиофайлов. | [audio.md](audio.md) |
| 17 | `!GrassWeb!` | Веб-фронтенд DSL и zero-dependency транслятор в HTML5 + CSS3 + Vanilla JS. | [WEB.md](WEB.md) |
| 18 | `!memory!` | Управление оперативной памятью, Arena Allocator, выделение буферов и упаковка чисел (`pack_u16`/`u32`/`u64`). | [memory.md](memory.md) |
| 19 | `!random!` | Генератор псевдослучайных чисел и строк. | [random.md](random.md) |
| 20 | `!time!` | Системные часы, монотонное время и профилирование (`start_time`, `stop_time`, `sleep_ms`). | [time.md](time.md) |
| 21 | `!GrassNet!` | Сетевые протоколы TCP/IP, HTTP/HTTPS запросы, DNS, ping и сокет-сервер. | [GrassNet.md](GrassNet.md) |
| 22 | `!json!` | Парсер, построитель, валидатор и минификатор JSON. | [json.md](json.md) |
| 23 | `!sys!` | Взаимодействие с ОС, буфер обмена, переменные окружения, аргументы командной строки `cli_args()`. | [sys.md](sys.md) |
| 24 | `!proc!` | Мониторинг и управление процессами ОС (`proc_find`, `proc_kill`, `proc_mem`, `proc_list`). | [proc.md](proc.md) |
| 25 | `!fsys!` | Файловая система и двоичный ввод-вывод (`fs_read_bytes`, `fs_write_bytes`, работа с каталогами). | [fsys.md](fsys.md) |
| 26 | `!tg!` | Создание Telegram-ботов через официальный HTTP Bot API. | [tg.md](tg.md) |
| 27 | `!thread!` (алиас `!async!`) | Системные потоки, фоновые асинхронные задачи и мьютексы. | [thread.md](thread.md) |
| 28 | `!ffi!` | Универсальный FFI: динамическая загрузка `.dll`/`.so`, поиск символов и вызов C-функций из скриптов VM. | [ffi.md](ffi.md) |
| 29 | `!langgen!` | Высокоуровневый движок создания собственных языков программирования и DSL. | [langgen.md](langgen.md) |
