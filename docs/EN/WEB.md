# `!GrassWeb!` Library — Zero-Dependency Web Engine & Transpiler (v5.0)

> **Status:** GrassGreen v5.0 Web Core  
> **Purpose:** Build responsive web UIs, landing pages, dashboards, and interactive web apps with zero external frameworks (compiles directly to HTML5 + CSS3 + Vanilla JS).  
> **Features:** Flexbox, CSS Grid, cards, tables, Glassmorphism, neon glow, animations, and the built-in `script-start` ... `script-end` client scripting engine.

---

## 1. Page Structure & HTML Elements

GrassWeb supports both paired `-start` / `-end` tags and compact brace blocks `{ ... }`.

### 1.1. Structural Containers
- `page-start` / `page-end` (or `page { ... }`) — root page container (`.grass-page`).
- `header-start` / `header-end` (or `header { ... }`) — site header (`<header>`).
- `footer-start` / `footer-end` (or `footer { ... }`) — site footer (`<footer>`).
- `nav-start` / `nav-end` (or `nav { ... }`) — navigation bar (`<nav>`).
- `section-start` / `section-end` (or `section { ... }`) — logical page section (`<section>`).
- `card-start` / `card-end` (or `card { ... }`) — styled content card (`.grass-card`).
- `box-start` / `box-end` (or `div-start` / `div-end` / `box { ... }`) — generic container (`<div>`).
- `row-start` / `row-end` — Flexbox row.
- `col-start` / `col-end` — Flexbox column.

### 1.2. Content Elements
- **Headings & Text:** `title = "Text"` / `h1 = "Text"`, `h2 = "Text"`, `h3 = "Text"`, `text = "Text"` / `p = "Text"`, `G1 .. G5 "Text"`.
- **Links & Images:** `link(url) = "Link Text"`, `img(url)` / `image(url)`.
- **Form Controls:** `input = "Placeholder"` (`enter = ...`), `textarea = "Placeholder"`, `select(Opt1, Opt2, ...)` (`drop-list(...)`), `btn = "Text"` (`button = ...`), `checkbox = "Label"`, `slider(min, max, default)`.
- **Tables:** `table-start` / `table-end`, `tr-start` / `tr-end`, `th = "Text"` / `th(Text)`, `td = "Text"` / `td(Text)`.
- **Media Background:** `video-bg(url)`.
- **Script Element IDs:** `<name>/element_id` or `id(element_id)`.

---

## 2. Styling & Layout: Flexbox & Grid

Style modifiers appear immediately **before** the target element or container:

### 2.1. Layout
- `flex()` / `flex(row)`, `flex(column)` / `flex(col)`, `flex(center)`.
- `grid(3)`, `grid("1fr 2fr 1fr")`, `gap(20)`, `align(center | left | right)`.

### 2.2. Spacing & Geometry
- `pad(20)` / `space(20)`, `pad(10, 20)`.
- `margin(15)` / `space-out(15)`.
- `width(100%)` / `width(400)`, `height(50)` / `height(100vh)`.
- `radius(12)` / `round-ob(12)`, `circle` / `circle()`.

### 2.3. Colors, Surfaces & Effects
- `color("#22c55e")`, `bg("#09090b")`, `grad("#22c55e", "#16a34a")`.
- `border(1, "#27272a")`, `shadow(20, 0.5)` / `shadowbox(20, 0.5)`.
- `glass(12, 0.08)` / `glass`, `neon("#00ffcc")`, `thick`.
- `hover("#15803d")`, `hover("#15803d", "#ffffff")`.
- `anim("pulse" | "float" | "spin" | "shake" | "slide", "1.5s")` / `animate(...)`.

---

## 3. Client-Side Scripting (`script-start` ... `script-end`)

- **Events:** `on-click(id)` ... `end-click`, `on-input(id)` ... `end-input`, `on-hover(id)` ... `end-hover`, `on-key("Enter")` ... `end-key`.
- **Timers:** `every(1000)` ... `end-every`, `wait(500)` ... `end-wait`.
- **Variables & Conditionals:** `var(count = 0)`, `add-var(count, 1)`, `chek(cond)` ... `else` ... `end-chek`, `val(id)`, `is-checked(id)`, `load(key)`.
- **DOM Updates:** `set-text(id, "Text")`, `set-val(id, "Value")`, `clear-val(id)`, `repaint-color(id, "#hex")`, `repaint-bg(id, "#hex")`, `hide(id)`, `show(id)`, `toggle(id)`, `set-img(id, "url")`, `play-anim(id, "shake", "0.5s")`.
- **Storage, Navigation & Dialogs:** `alert("...")`, `log("...")` / `gout << "..." << endl`, `save(key, val)`, `go(url)`, `reload()`, `sound(url)`.

---

## 4. Complete Example: Responsive Landing Page

```grass
!GrassGreen!
!GrassWeb!

page-start
    header-start
        color(#22c55e)
        thick
        h2 = GrassGreen Cloud

        nav-start
            link("#features") = Features
            link("#pricing") = Pricing
            link("#demo") = Demo
            btn = Dashboard
        nav-end
    header-end

    section-start
        align(center)
        pad(40)
        neon(#00ffcc)
        title = Modern Web Interfaces with GrassGreen

        color(#a1a1aa)
        pad(10)
        p = Declarative layout, Glassmorphism, reactive scripts, and zero runtime bloat.

        gap(15)
        flex(center)
        row-start
            bg(#22c55e)
            color(#09090b)
            thick
            btn = Get Started

            glass(12, 0.08)
            border(1, #3f3f46)
            btn = API Docs
        row-end
    section-end

    grid(3)
    gap(20)
    pad(30)
    section-start
        card-start
            color(#22c55e)
            thick
            h3 = Speed
            color(#d4d4d8)
            p = Instant compilation to clean HTML5 and CSS3 without Webpack or Node.js.
        card-end

        card-start
            color(#38bdf8)
            thick
            h3 = Flexbox & Grid
            color(#d4d4d8)
            p = Responsive grids, gaps, rounded corners, and frosted glass surfaces.
        card-end

        card-start
            color(#f59e0b)
            thick
            h3 = Reactivity
            color(#d4d4d8)
            p = Built-in script-start engine with every() timers and on-click handlers.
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

            h2 = Interactive Click Counter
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
                btn = Click (+1)

                <name>/btn_reset
                bg(#27272a)
                color(#ef4444)
                btn = Reset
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
