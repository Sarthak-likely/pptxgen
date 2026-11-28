# pptx_gen — generate valid .pptx from C

> **Slidescript**: a tiny custom language (compiler in C) that describes a
> presentation and emits a `.pptx` via this library. See the
> [Slidescript](#slidescript) section below.

Zero-external-dependency C11 program that writes Office Open XML PowerPoint
files directly, including a small built-in ZIP writer. Produces archives that
open in Microsoft PowerPoint and LibreOffice Impress without "repair" prompts.

## Files
- `slidescript.c` — the entire program in one file: the Slidescript compiler
  + the `pptx_gen` engine + a built-in minimal ZIP writer (no external code).
  Nothing else to link.
- `pptx_gen.h` — public API (fluent layout helpers, structs).
- `tools/validate.py` — structural OpenXML validator.
- `Makefile` — builds `present` from `slidescript.c` (tcc preferred, gcc fallback).

## Build & run
Arch packages needed:
```
sudo pacman -S --needed base-devel tcc
make            # tcc preferred, gcc fallback
./present demo.pres output.pptx
```
Manual gcc build:
```
gcc -std=gnu11 -O2 -Wall -Wextra slidescript.c -o present
```
(`gnu11` exposes the POSIX stdio that the inlined miniz uses.)

An input `.pres` is required; run `./present -h` (or `--help`) for usage,
and `./present` with no arguments prints the usage and exits with an error.

## Example
```c
Presentation *deck = create_presentation();
Slide *s1 = add_slide(deck);

Element *title = put_title(s1, "Hello World");
title->at(title, 100, 80)->size(title, 800, 100)
     ->font_size(title, 44)->color(title, 0x1F4E79);

Element *body = put_textbox(s1, "Below the title");
body->below(body, title, 20)->size(body, 800, 300);

save_presentation(deck, "output.pptx");
free_presentation(deck);
```

## Layout helpers (all pixels, 96 dpi; 1 px = 9525 EMU)
- `->at(x, y)` / `->size(w, h)`
- `->below(elem, gap)` — below `elem`, left-aligned
- `->right_of(elem, gap)` — right of `elem`, top-aligned
- `->font_size(pt)`, `->bold(on)`, `->color(hex_rgb)`

## Shapes
Create with `put_shape(slide, SHAPE_*, NULL)` and style with fluent methods:
- presets: `SHAPE_RECT`, `SHAPE_ROUND_RECT`, `SHAPE_ELLIPSE`, `SHAPE_TRIANGLE`,
  `SHAPE_DIAMOND`, `SHAPE_HEXAGON`, `SHAPE_STAR5`, `SHAPE_HEART`
- `->fill(hex_rgb)`, `->line_color(hex_rgb)`, `->line_width(pt)`
```c
Element *box = put_shape(s1, SHAPE_RECT, NULL);
box->at(box, 100, 250)->size(box, 200, 120)
   ->fill(box, 0x4F81BD)->line_color(box, 0x1F4E79)->line_width(box, 3);
```

## Images (incl. SVG)
`put_image(slide, path, fallback_png)` embeds an image file (SVG, PNG, JPEG,
GIF, BMP). For SVG you may pass a PNG `fallback_png` that older PowerPoint
builds display; pass `NULL` to embed the SVG alone (works in LibreOffice and
modern PowerPoint). The returned element takes the usual `->at()/->size()`.
```c
Element *logo = put_image(s1, "logo.svg", "logo.png");   /* SVG + PNG fallback */
logo->at(logo, 100, 250)->size(logo, 360, 360);

Element *photo = put_image(s1, "photo.jpg", NULL);        /* plain raster */
photo->right_of(photo, logo, 50)->size(photo, 260, 260);
```

## Bullet lists
Create an empty text box, then append paragraphs with `->bullet()` (•),
`->number()` (1. 2. 3.), or `->para()` (no marker):
```c
Element *list = put_textbox(s1, NULL);
list->at(list, 100, 420)->size(list, 380, 300)->font_size(list, 18);
list->bullet(list, "A non-numbered point")->bullet(list, "Another bullet");
list->number(list, "First numbered step")->number(list, "Second numbered step");
```

## Slidescript (custom presentation language)

`slidescript.c` is a small compiler in C for an indentation-based language that
compiles straight to `.pptx`, using the engine embedded in the same file.

- flush-left lines:
  - `deck widescreen` (or `standard`) sets the slide size (16:9 vs 4:3)
  - `deck font "Name"` / `deck color HEX` set default text font/color
  - `slide [background HEX]` starts a slide (optional slide background)
  - `duration N` sets that slide's auto-advance time in seconds (timed show)
  - `transition fade|wipe` sets a slide transition
  - `footer "…"` adds a bottom footer to the current slide
  - `notes "…"` sets that slide's speaker notes
  - `let name = value` defines a variable (usable later as `{name}`)
  - `include "file.pres"` splices another file in at that point
  - `repeat N` repeats the indented block below N times (`$n` = iteration)
  - `if $n == 2` / `else` run blocks conditionally
  - `macro name` / `call name` define and invoke a reusable block
  - element lines add to the current slide:
    `title|text "…" [as name]`, `bullets`, `numbers`,
    `shape <kind> [as name]`, `image <path> [fallback <png>] [as name]`,
    `table R C [as name]`, `chart column|line [as name]`
- indented lines: properties of the current element
  - geometry: `at X Y`, `size W H`, `top Y`, `left X`
  - alignment: `center_x`, `center_y`, `right`, `bottom` (relative to slide)
  - relative placement: `below name GAP`, `right_of name GAP` (name = `as name`)
  - styling: `font "Name"`, `font_size PT`, `bold`, `line_spacing PCT`,
    `color HEX`, `fill HEX`, `line_color HEX`, `line_width PT`, `rotate DEG`
  - advanced fills: `fill_gradient c1 c2`, `fill_alpha P`, `line_alpha P`
  - image filter: `grayscale`
  - hyperlink: `link "https://…"`
  - bullets: `bullet_char "…"`, `bullet_color HEX`, `level N`
  - table cells: `cell R C "…"`
  - charts: `chart_title "…"`, `cat "…"`, `value N` (repeat cat/value per point)
  - text: `item "…"` (bullet/number), `para "…"` (plain paragraph)
- Strings support interpolation (`{var}`, `$n`), escapes (`\n`, `\t`, `\\`,
  `\"` — `\n` renders a real line break), and inline rich-text markup:
  `[b]…[/b]` bold, `[i]…[/i]` italic, `[c=HEX]…[/c]` color,
  `[f=Name]…[/f]` font.
- Diagnostics: `./present input.pres --diagnose` prints a full layout report
  (every slide and item with position/size and styling) without writing a file.
- `--warn-unused` additionally warns about element names never used by
  `below`/`right_of` (off by default, so naming for clarity is quiet).
- `#` starts a comment; quoted strings may contain spaces.

Element names (`as`) are per-slide. `repeat` bodies may contain `slide`
(produces many slides) or only elements (fills the current slide).

Build and run:
```sh
make present
./present demo.pres output.pptx     # -> output.pptx
```

`demo.pres` is a 9-slide deck (welcome, macro-generated chapters, a table with
notes, a chart, and images) using the same `sample.svg` / `sample.png` assets.
