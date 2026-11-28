#ifndef PPTX_GEN_H
#define PPTX_GEN_H

/* pptx_gen.h - Generate valid .pptx (Office Open XML) files from plain C.
 *
 * Zero external dependencies beyond the C standard library and miniz
 * (single-file ZIP writer). Entries use forward slashes and EMU conversion
 * is handled internally (1 px @ 96 dpi = 9525 EMU).
 *
 * Fluent syntax example (name the element once, then chain):
 *
 *   Presentation *deck = create_presentation();
 *   Slide *s1 = add_slide(deck);
 *   Element *title = put_title(s1, "Hello World");
 *   title->at(title, 100, 80)->size(title, 800, 100)
 *        ->font_size(title, 44)->color(title, 0x1F4E79);
 *   Element *body = put_textbox(s1, "Below the title");
 *   body->below(body, title, 20)->size(body, 800, 300);
 *   save_presentation(deck, "output.pptx");
 *   free_presentation(deck);
 *
 * Additional features:
 *   - Shapes: put_shape(slide, SHAPE_*, NULL) + ->fill()/->line_color()/->line_width()
 *   - Bullet lists: put_textbox(slide, NULL) then ->bullet()/->number()/->para()
 */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Presentation Presentation;
typedef struct Slide Slide;
typedef struct Element Element;

/* Preset shape geometries (passed to put_shape). */
enum {
    SHAPE_RECT = 1,
    SHAPE_ROUND_RECT,
    SHAPE_ELLIPSE,
    SHAPE_TRIANGLE,
    SHAPE_DIAMOND,
    SHAPE_HEXAGON,
    SHAPE_STAR5,
    SHAPE_HEART
};

/* One paragraph (text line) of an element. `bullet` selects the marker:
 * 0 = none, 1 = bullet (-), 2 = auto-number (1. 2. 3.). */
typedef struct Para {
    char *text;
    int bullet;
} Para;

/* A single shape on a slide (title, text box, auto-shape, or picture). */
struct Element {
    int kind;          /* 0 = title placeholder, 1 = text box, 2 = shape, 3 = picture */
    int id;            /* unique per-slide shape id (group shape is 1) */
    int shape;         /* SHAPE_* preset when kind == 2 */
    long x, y, w, h;  /* geometry in pixels, 96 dpi */
    int fsz;           /* font size, points */
    int bld;           /* 1 = bold */
    int lspc;          /* line spacing, percent (0 = default) */
    unsigned rgb;      /* text color, 0xRRGGBB */
    int rot;           /* rotation, degrees (0 = none) */
    char *font;        /* typeface name, or NULL for default */
    char *link;        /* external hyperlink URL, or NULL */
    int link_rid;      /* assigned hyperlink relationship id (0 = none) */
    char *bu_char;     /* bullet glyph (UTF-8), or NULL for default '•' */
    unsigned bu_clr;   /* bullet color, 0xRRGGBB */
    int has_bu_clr;    /* 1 when bullet color was set */
    int bu_lvl;        /* bullet indent level (0..4) */
    /* table (kind == 4) */
    int rows, cols;
    char ***cell;      /* [r][c] grid of strings */
    /* advanced fills */
    unsigned grad1, grad2;
    int has_grad;      /* 1 when a two-color gradient fill is set */
    int fill_a, line_a; /* alpha percent (1..100), or -1 when unset */
    /* image adjustments (kind == 3) */
    int grayscl;       /* 1 = grayscale filter */
    /* chart (kind == 5) */
    int chart_kind;    /* 0 column, 1 line */
    char *ctitle;
    char **cats; int ncats, ccaps;
    long *vals; int nvals, cvaps;
    int chart_no, chart_rid;
    unsigned fillc;     /* shape fill color, 0xRRGGBB */
    int has_fill;       /* 1 when fill() was called */
    unsigned line;      /* shape outline color, 0xRRGGBB */
    int has_line;       /* 1 when line_color() was called */
    int line_w;         /* outline width, points */
    Para *paras;        /* text paragraphs */
    int nparas, cparas;
    /* picture (kind == 3) */
    char *img_path;     /* source image file path (SVG, PNG, JPEG, ...) */
    char *img_fb;       /* optional PNG fallback path (for SVG); NULL if none */
    int img_is_svg;     /* 1 when the primary image is an SVG */
    char img_ext[8];    /* lowercased primary extension, e.g. "svg", "png" */
    int img_no;         /* assigned media part index (primary) */
    int img_fb_no;      /* assigned media part index (fallback), 0 = none */
    int img_rid;        /* assigned relationship id (primary) */
    int img_fb_rid;     /* assigned relationship id (fallback), 0 = none */
    Element *next;

    /* Fluent methods (each returns the element for chaining). */
    Element *(*at)(Element *self, long x, long y);
    Element *(*size)(Element *self, long w, long h);
    Element *(*below)(Element *self, Element *other, long gap_px);
    Element *(*right_of)(Element *self, Element *other, long gap_px);
    Element *(*font_size)(Element *self, int pt);
    Element *(*bold)(Element *self, int on);
    Element *(*color)(Element *self, unsigned hex_rgb);
    Element *(*fill)(Element *self, unsigned hex_rgb);
    Element *(*line_color)(Element *self, unsigned hex_rgb);
    Element *(*line_width)(Element *self, int pt);
    Element *(*bullet)(Element *self, const char *text);   /* append bulleted paragraph */
    Element *(*number)(Element *self, const char *text);   /* append numbered paragraph */
    Element *(*para)(Element *self, const char *text);     /* append plain paragraph */
};

/* A slide within the deck. */
struct Slide {
    int id;     /* 1-based slide number */
    int sldId;  /* id used in presentation.xml (>= 256) */
    int count;  /* running shape-id counter */
    unsigned bg;    /* background color 0xRRGGBB */
    int has_bg;     /* 1 when a background was set */
    int dur_ms;     /* auto-advance time in ms (timing hint) */
    int has_dur;    /* 1 when a duration was set */
    int trans;      /* transition type: 0 none, 1 fade, 2 wipe */
    char *notes;    /* speaker notes text, or NULL */
    int notes_rid;  /* assigned notes-slide relationship id (0 = none) */
    Element *elements;
    Element *last;
    Slide *next;
};

/* The presentation (deck). */
struct Presentation {
    int slide_count;
    int media;      /* running counter for embedded media part files */
    long sw, sh;    /* slide size in EMU (default 4:3 10x7.5in) */
    Slide *slides;
    Slide *last_slide;
};

/* ---- Lifecycle ---- */
Presentation *create_presentation(void);
Slide *add_slide(Presentation *deck);

/* ---- Shape factories ---- */
Element *put_title(Slide *slide, const char *text);
Element *put_textbox(Slide *slide, const char *text);
Element *put_shape(Slide *slide, int shape_kind, const char *text);
/* Embed an image file (SVG, PNG, JPEG, GIF, BMP). For SVG files you may also
 * supply `fallback_png` (a PNG path) that older PowerPoint builds show; pass
 * NULL to embed the SVG alone. Returns an element you can position/size. */
Element *put_image(Slide *slide, const char *path, const char *fallback_png);
/* Create a table with `rows` x `cols` empty cells. Fill cells with table_set().
 * Returns an element you can position/size. */
Element *put_table(Slide *slide, int rows, int cols);
/* Set the text of table cell (r, c). */
void table_set(Element *e, int r, int c, const char *text);
/* Create a chart (kind 0 = column, 1 = line). Fill with chart_add_cat() /
 * chart_add_val() (same count) and chart_title(). */
Element *put_chart(Slide *slide, int kind);
void chart_add_cat(Element *e, const char *cat);
void chart_add_val(Element *e, long value);
void chart_title(Element *e, const char *title);

/* ---- Output ---- */
/* Writes a valid .pptx ZIP archive to `path`. Returns 1 on success. */
int save_presentation(Presentation *deck, const char *path);

/* Frees every slide, element, paragraph and string owned by the deck. */
void free_presentation(Presentation *deck);

#ifdef __cplusplus
}
#endif

#endif /* PPTX_GEN_H */
