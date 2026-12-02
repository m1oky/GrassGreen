# Библиотека `!GrassWeb!` — Веб-движок и транслятор нового поколения (v5.0)

> **Статус:** Веб-ядро GrassGreen v5.0  
> **Назначение:** Создание современных адаптивных веб-интерфейсов, посадочных страниц (Landing Page), дашбордов и интерактивных веб-приложений без внешних фреймворков и зависимостей (Zero-dependency HTML5 + CSS3 + Vanilla JS транслятор).  
> **Особенности:** Поддержка Flexbox, CSS Grid, карточек, таблиц, Glassmorphism, неонового свечения, анимаций и встроенного скриптового движка сценариев `script-start` ... `script-end`.

---

## 1. Структура страницы и HTML-элементы

В GrassWeb поддерживается как классический синтаксис парных блоков `-start` / `-end`, так и компактная блочная форма со скобками `{ ... }`.

### 1.1. Структурные контейнеры
- `page-start` / `page-end` (или `page { ... }`) — корневой контейнер страницы (`.grass-page`).
- `header-start` / `header-end` (или `header { ... }`) — шапка сайта (`<header>`).
- `footer-start` / `footer-end` (или `footer { ... }`) — подвал сайта (`<footer>`).
- `nav-start` / `nav-end` (или `nav { ... }`) — навигационная панель (`<nav>`).
- `section-start` / `section-end` (или `section { ... }`) — логическая секция страницы (`<section>`).
- `card-start` / `card-end` (или `card { ... }`) — карточка контента (`.grass-card`).
- `box-start` / `box-end` (или `div-start` / `div-end` / `box { ... }`) — универсальный блок (`<div>`).
- `row-start` / `row-end` — гибкая строка (Flexbox Row).
- `col-start` / `col-end` — гибкая колонка (Flexbox Column).

### 1.2. Контентные элементы
- **Заголовки и текст:** `title = "Текст"` / `h1 = "Текст"`, `h2 = "Текст"`, `h3 = "Текст"`, `text = "Текст"` / `p = "Текст"`, `G1 .. G5 "Текст"`.
- **Ссылки и изображения:** `link(url) = "Текст ссылки"`, `img(url)` / `image(url)`.
- **Элементы форм:** `input = "Плейсхолдер"` (`enter = ...`), `textarea = "Плейсхолдер"`, `select(Опция1, Опция2, ...)` (`drop-list(...)`), `btn = "Текст"` (`button = ...`), `checkbox = "Текст"`, `slider(min, max, default)`.
- **Таблицы:** `table-start` / `table-end`, `tr-start` / `tr-end`, `th = "Текст"` / `th(Текст)`, `td = "Текст"` / `td(Текст)`.
- **Медиа-фон:** `video-bg(url)`.
- **Именование элементов для скриптов:** `<name>/id_элемента` или `id(id_элемента)`.

---

## 2. Стилизация и раскладка: Flexbox & Grid

Модификаторы стилей объявляются **перед** элементом или контейнером, к которому они применяются:

### 2.1. Раскладка (Layout)
- `flex()` / `flex(row)`, `flex(column)` / `flex(col)`, `flex(center)`.
- `grid(3)`, `grid("1fr 2fr 1fr")`, `gap(20)`, `align(center | left | right)`.

### 2.2. Отступы и геометрия
- `pad(20)` / `space(20)`, `pad(10, 20)`.
- `margin(15)` / `space-out(15)`.
- `width(100%)` / `width(400)`, `height(50)` / `height(100vh)`.
- `radius(12)` / `round-ob(12)`, `circle` / `circle()`.

### 2.3. Цвета, фон и эффекты
- `color("#22c55e")`, `bg("#09090b")`, `grad("#22c55e", "#16a34a")`.
- `border(1, "#27272a")`, `shadow(20, 0.5)` / `shadowbox(20, 0.5)`.
- `glass(12, 0.08)` / `glass`, `neon("#00ffcc")`, `thick`.
- `hover("#15803d")`, `hover("#15803d", "#ffffff")`.
- `anim("pulse" | "float" | "spin" | "shake" | "slide", "1.5s")` / `animate(...)`.

---

## 3. Интерактивная логика и события (`script-start` ... `script-end`)

- **События:** `on-click(id)` ... `end-click`, `on-input(id)` ... `end-input`, `on-hover(id)` ... `end-hover`, `on-key("Enter")` ... `end-key`.
- **Таймеры и задержки:** `every(1000)` ... `end-every`, `wait(500)` ... `end-wait`.
- **Переменные и условия:** `var(count = 0)`, `add-var(count, 1)`, `chek(условие)` ... `else` ... `end-chek`, `val(id)`, `is-checked(id)`, `load(key)`.
- **Динамическое изменение DOM:** `set-text(id, "Текст")`, `set-val(id, "Значение")`, `clear-val(id)`, `repaint-color(id, "#hex")`, `repaint-bg(id, "#hex")`, `hide(id)`, `show(id)`, `toggle(id)`, `set-img(id, "url")`, `play-anim(id, "shake", "0.5s")`.
- **Хранилище, навигация и диалоги:** `alert("...")`, `log("...")` / `gout << "..." << endl`, `save(key, val)`, `go(url)`, `reload()`, `sound(url)`.

---

## 4. Полный практический пример: Современный адаптивный лендинг

```grass
!GrassGreen!
!GrassWeb!

page-start
    header-start
        color(#22c55e)
        thick
        h2 = GrassGreen Cloud

        nav-start
            link("#features") = Преимущества
            link("#pricing") = Тарифы
            link("#demo") = Демо
            btn = Личный кабинет
        nav-end
    header-end

    section-start
        align(center)
        pad(40)
        neon(#00ffcc)
        title = Современные Веб-Интерфейсы на GrassGreen

        color(#a1a1aa)
        pad(10)
        p = Декларативная верстка, аппаратный Glassmorphism, реактивные сценарии и нулевой вес рантайма.

        gap(15)
        flex(center)
        row-start
            bg(#22c55e)
            color(#09090b)
            thick
            btn = Начать работу

            glass(12, 0.08)
            border(1, #3f3f46)
            btn = Документация API
        row-end
    section-end

    grid(3)
    gap(20)
    pad(30)
    section-start
        card-start
            color(#22c55e)
            thick
            h3 = Быстродействие
            color(#d4d4d8)
            p = Мгновенная компиляция в чистый HTML5 и CSS3 без Webpack и Node.js.
        card-end

        card-start
            color(#38bdf8)
            thick
            h3 = Стили и Flexbox/Grid
            color(#d4d4d8)
            p = Адаптивные сетки, gap, скругления radius и эффект матового стекла.
        card-end

        card-start
            color(#f59e0b)
            thick
            h3 = Реактивность
            color(#d4d4d8)
            p = Встроенный скриптовый движок script-start с таймерами every() и on-click.
        card-end
    section-end

    pad(30)
    section-start
        box-start
            glass(16, 0.06)
            border(1, #27272a)
            radius(16)
            pad(30)
            align(center)

            h2 = Интерактивный счетчик кликов
            <name>/counter_val
            color(#00ffcc)
            thick
            h1 = 0

            gap(15)
            flex(center)
            row-start
                <name>/btn_click
                bg(#16a34a)
                color(#ffffff)
                btn = Кликнуть (+1)

                <name>/btn_reset
                bg(#27272a)
                color(#ef4444)
                btn = Сбросить
            row-end
        box-end
    section-end

    footer-start
        color(#71717a)
        p = © 2026 GrassGreen Compiler v5.0.
    footer-end
page-end

script-start
    var(total_clicks = 0)

    on-click(btn_click)
        add-var(total_clicks, 1)
        set-text(counter_val, {total_clicks})
    end-click

    on-click(btn_reset)
        var(total_clicks = 0)
        set-text(counter_val, 0)
    end-click
script-end
```
