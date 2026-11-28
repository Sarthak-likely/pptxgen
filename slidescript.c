/* slidescript.c — fully unified single-file build of the Slidescript
 * compiler + the pptx_gen engine + miniz (public-domain ZIP writer).
 * Pure glibc; no external files required beyond this one and pptx_gen.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "pptx_gen.h"
#define MINIZ_NO_ZLIB_APIS
#define PX 9525L

/* ---- mini-zip: minimal ZIP writer (stored entries + CRC32) ---- */
#include <stdint.h>
typedef unsigned int mz_uint;
typedef uint16_t mz_uint16;
typedef uint32_t mz_uint32;
typedef uint64_t mz_uint64;
typedef int mz_bool;
#define MZ_DEFAULT_COMPRESSION (-1)

typedef struct {
    FILE *f;                 /* file sink (NULL when heap) */
    unsigned char *mem;      /* heap sink */
    size_t mem_len, mem_cap;
    struct mz_cd { char *name; mz_uint32 crc, csize, usize, off; } *cd;
    int ncd, cd_cap;
    mz_uint32 cd_size;
} mz_zip_archive;

static mz_uint32 mz_crc_table[256];
static int mz_crc_init;
static void mz_crc_build(void){
    mz_uint i,j;
    for(i=0;i<256;i++){ mz_uint c=i; for(j=0;j<8;j++) c=(c&1)?(c>>1)^0xEDB88320u:(c>>1); mz_crc_table[i]=c; }
}
static mz_uint32 mz_crc32(mz_uint32 crc, const void *p, size_t n){
    const unsigned char *q=(const unsigned char*)p;
    if(!mz_crc_init){ mz_crc_build(); mz_crc_init=1; }
    crc ^= 0xFFFFFFFFu;
    while(n--) crc = mz_crc_table[(crc ^ *q++) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

static size_t mz_sink(mz_zip_archive *z, const void *p, size_t n){
    if(z->f) return fwrite(p,1,n,z->f)==n ? n : 0;
    if(z->mem_len + n > z->mem_cap){
        size_t nc = z->mem_cap ? z->mem_cap : 1024;
        while(nc < z->mem_len + n) nc <<= 1;
        z->mem = realloc(z->mem, nc);
        z->mem_cap = nc;
    }
    memcpy(z->mem + z->mem_len, p, n);
    z->mem_len += n;
    return n;
}
static mz_uint64 mz_pos(mz_zip_archive *z){
    return z->f ? (mz_uint64)ftell(z->f) : (mz_uint64)z->mem_len;
}
static void mz_w16(unsigned char *d, mz_uint v){ d[0]=(unsigned char)(v&0xFF); d[1]=(unsigned char)((v>>8)&0xFF); }
static void mz_w32(unsigned char *d, mz_uint32 v){ d[0]=(unsigned char)(v&0xFF); d[1]=(unsigned char)((v>>8)&0xFF); d[2]=(unsigned char)((v>>16)&0xFF); d[3]=(unsigned char)((v>>24)&0xFF); }

static mz_bool mz_cd_push(mz_zip_archive *z, const char *name, mz_uint32 crc, mz_uint32 csize, mz_uint32 usize, mz_uint32 off){
    if(z->ncd >= z->cd_cap){
        z->cd_cap = z->cd_cap ? z->cd_cap*2 : 16;
        z->cd = realloc(z->cd, (size_t)z->cd_cap * sizeof(*z->cd));
    }
    struct mz_cd *e = &z->cd[z->ncd++];
    size_t l = strlen(name);
    e->name = malloc(l+1); memcpy(e->name,name,l+1);
    e->crc=crc; e->csize=csize; e->usize=usize; e->off=off;
    return 1;
}
static mz_bool mz_local_header(mz_zip_archive *z, const char *name, mz_uint32 crc, mz_uint32 csize, mz_uint32 usize){
    unsigned char h[30];
    size_t nl = strlen(name);
    mz_uint32 off = (mz_uint32)mz_pos(z);
    memset(h,0,sizeof h);
    mz_w32(h,0x04034b50u);
    mz_w16(h+4,20);
    mz_w16(h+6,0x0800);
    mz_w16(h+8,0);
    mz_w16(h+10,0); mz_w16(h+12,0x21);
    mz_w32(h+14,crc);
    mz_w32(h+18,csize);
    mz_w32(h+22,usize);
    mz_w16(h+26,(mz_uint)nl);
    mz_w16(h+28,0);
    if(mz_sink(z,h,sizeof h)!=sizeof h) return 0;
    if(mz_sink(z,name,nl)!=nl) return 0;
    return mz_cd_push(z,name,crc,csize,usize,off);
}

mz_bool mz_zip_writer_init_file(mz_zip_archive *z, const char *path, mz_uint64 reserve){
    (void)reserve;
    memset(z,0,sizeof *z);
    z->f = fopen(path,"wb");
    return z->f != NULL;
}
mz_bool mz_zip_writer_init_heap(mz_zip_archive *z, size_t reserve, size_t initial){
    (void)reserve; (void)initial;
    memset(z,0,sizeof *z);
    return 1;
}
mz_bool mz_zip_writer_add_mem(mz_zip_archive *z, const char *name, const void *buf, size_t size, mz_uint level){
    (void)level;
    mz_uint32 crc = mz_crc32(0,buf,size);
    if(!mz_local_header(z,name,crc,(mz_uint32)size,(mz_uint32)size)) return 0;
    return mz_sink(z,buf,size) == size;
}
mz_bool mz_zip_writer_add_file(mz_zip_archive *z, const char *name, const char *src, const void *comment, mz_uint16 csz, mz_uint level){
    (void)comment;(void)csz;(void)level;
    FILE *fs = fopen(src,"rb");
    if(!fs) return 0;
    unsigned char buf[8192];
    size_t n; mz_uint32 crc=0; mz_uint64 size=0;
    while((n=fread(buf,1,sizeof buf,fs))>0){ crc=mz_crc32(crc,buf,n); size+=n; }
    fclose(fs);
    if(!mz_local_header(z,name,crc,(mz_uint32)size,(mz_uint32)size)) return 0;
    fs=fopen(src,"rb"); if(!fs) return 0;
    mz_bool ok=1;
    while((n=fread(buf,1,sizeof buf,fs))>0){ if(mz_sink(z,buf,n)!=n){ ok=0; break; } }
    fclose(fs);
    return ok;
}
mz_bool mz_zip_writer_finalize_archive(mz_zip_archive *z){
    mz_uint32 cd_off = (mz_uint32)mz_pos(z);
    int i;
    for(i=0;i<z->ncd;i++){
        struct mz_cd *e=&z->cd[i];
        unsigned char h[46];
        size_t nl=strlen(e->name);
        memset(h,0,sizeof h);
        mz_w32(h,0x02014b50u);
        mz_w16(h+4,20); mz_w16(h+6,20);
        mz_w16(h+8,0x0800); mz_w16(h+10,0);
        mz_w16(h+12,0); mz_w16(h+14,0x21);
        mz_w32(h+16,e->crc);
        mz_w32(h+20,e->csize);
        mz_w32(h+24,e->usize);
        mz_w16(h+28,(mz_uint)nl);
        mz_w16(h+30,0); mz_w16(h+32,0); mz_w16(h+34,0);
        mz_w16(h+36,0); mz_w32(h+38,0);
        mz_w32(h+42,e->off);
        if(mz_sink(z,h,sizeof h)!=sizeof h) return 0;
        if(mz_sink(z,e->name,nl)!=nl) return 0;
    }
    z->cd_size = (mz_uint32)(mz_pos(z) - cd_off);
    {
        unsigned char eo[22];
        memset(eo,0,sizeof eo);
        mz_w32(eo,0x06054b50u);
        mz_w16(eo+4,0); mz_w16(eo+6,0);
        mz_w16(eo+8,(mz_uint)z->ncd); mz_w16(eo+10,(mz_uint)z->ncd);
        mz_w32(eo+12,z->cd_size);
        mz_w32(eo+16,cd_off);
        mz_w16(eo+20,0);
        if(mz_sink(z,eo,sizeof eo)!=sizeof eo) return 0;
    }
    return 1;
}
mz_bool mz_zip_writer_end(mz_zip_archive *z){
    if(z->f){ fclose(z->f); z->f=NULL; }
    if(z->cd){ for(int i=0;i<z->ncd;i++) free(z->cd[i].name); free(z->cd); z->cd=NULL; }
    if(z->mem){ free(z->mem); z->mem=NULL; }
    z->mem_len=z->mem_cap=0; z->ncd=0;
    return 1;
}
mz_bool mz_zip_writer_finalize_heap_archive(mz_zip_archive *z, void **ppBuf, size_t *pSize){
    if(!mz_zip_writer_finalize_archive(z)) return 0;
    *ppBuf = z->mem;
    *pSize = z->mem_len;
    z->mem = NULL; z->mem_len = z->mem_cap = 0;
    return 1;
}

/* ---------------- dynamic string builder ---------------- */
typedef struct { char *p; size_t n, cap; } SB;

static void sb_grow(SB *s, size_t extra) {
    size_t need = s->n + extra + 1;
    if (need > s->cap) {
        size_t nc = s->cap ? s->cap : 64;
        while (nc < need) nc <<= 1;
        s->p = realloc(s->p, nc);
        s->cap = nc;
    }
}
static void sb_c(SB *s, char c) { sb_grow(s, 1); s->p[s->n++] = c; }
static void sb_mem(SB *s, const char *t, size_t len) {
    sb_grow(s, len);
    memcpy(s->p + s->n, t, len);
    s->n += len;
}
static void sb_str(SB *s, const char *t) { sb_mem(s, t, strlen(t)); }
static void sb_num(SB *s, long v) {
    char b[32]; int l = snprintf(b, sizeof b, "%ld", v); sb_mem(s, b, (size_t)l);
}
static char *sb_done(SB *s) { sb_grow(s, 0); s->p[s->n] = 0; return s->p; }
static void sb_esc(SB *s, const char *t) {   /* XML text escaping */
    for (; *t; t++)
        switch (*t) {
            case '&': sb_str(s, "&amp;"); break;
            case '<': sb_str(s, "&lt;"); break;
            case '>': sb_str(s, "&gt;"); break;
            case '"': sb_str(s, "&quot;"); break;
            case '\'': sb_str(s, "&apos;"); break;
            default: sb_c(s, *t);
        }
}
static void sb_hex(SB *s, unsigned v) {
    char c[8]; snprintf(c, sizeof c, "%06X", v); sb_str(s, c);
}
static int phxd(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static unsigned parse_hex(const char *s) {
    unsigned v = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    for (; *s; s++) {
        int d = phxd((unsigned char)*s);
        if (d < 0) break;
        v = (v << 4) | (unsigned)d;
    }
    return v;
}
static void sb_clr(SB *out, unsigned v, int alpha);

static char *dup_s(const char *s) {
    size_t n = strlen(s);
    char *p = malloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}

static int ext_eq(const char *s, const char *e) {
    while (*s && *e) {
        if (tolower((unsigned char)*s++) != tolower((unsigned char)*e++)) return 0;
    }
    return !*s && !*e;
}
static void store_ext(Element *e) {
    const char *dot = strrchr(e->img_path, '.');
    if (!dot) { strcpy(e->img_ext, "png"); return; }
    dot++;
    if (ext_eq(dot, "svg")) { strcpy(e->img_ext, "svg"); e->img_is_svg = 1; }
    else if (ext_eq(dot, "jpg") || ext_eq(dot, "jpeg")) strcpy(e->img_ext, "jpeg");
    else if (ext_eq(dot, "gif")) strcpy(e->img_ext, "gif");
    else if (ext_eq(dot, "bmp")) strcpy(e->img_ext, "bmp");
    else strcpy(e->img_ext, "png");
}

/* ---------------- paragraphs ---------------- */
static void para_append(Element *e, const char *text, int bullet) {
    if (e->nparas >= e->cparas) {
        int nc = e->cparas ? e->cparas * 2 : 4;
        e->paras = realloc(e->paras, (size_t)nc * sizeof(Para));
        e->cparas = nc;
    }
    Para *p = &e->paras[e->nparas++];
    p->text = dup_s(text ? text : "");
    p->bullet = bullet;
}

/* ---------------- fluent element methods ---------------- */
static Element *m_at(Element *e, long x, long y) { e->x = x; e->y = y; return e; }
static Element *m_size(Element *e, long w, long h) { e->w = w; e->h = h; return e; }
static Element *m_below(Element *e, Element *o, long g) { e->x = o->x; e->y = o->y + o->h + g; return e; }
static Element *m_rightof(Element *e, Element *o, long g) { e->x = o->x + o->w + g; e->y = o->y; return e; }
static Element *m_font(Element *e, int pt) { e->fsz = pt; return e; }
static Element *m_bold(Element *e, int b) { e->bld = b; return e; }
static Element *m_color(Element *e, unsigned c) { e->rgb = c; return e; }
static Element *m_fill(Element *e, unsigned c) { e->fillc = c; e->has_fill = 1; return e; }
static Element *m_line(Element *e, unsigned c) { e->line = c; e->has_line = 1; return e; }
static Element *m_lw(Element *e, int w) { e->line_w = w; e->has_line = 1; return e; }
static Element *m_bullet(Element *e, const char *t) { para_append(e, t, 1); return e; }
static Element *m_number(Element *e, const char *t) { para_append(e, t, 2); return e; }
static Element *m_para(Element *e, const char *t) { para_append(e, t, 0); return e; }

static Element *el_new(int kind, int shape, const char *text) {
    Element *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->kind = kind;
    e->shape = shape;
    e->fsz = 18;
    e->rgb = 0x000000;
    e->fill_a = -1;
    e->line_a = -1;
    if (kind <= 1) para_append(e, text, 0);
    e->at = m_at;
    e->size = m_size;
    e->below = m_below;
    e->right_of = m_rightof;
    e->font_size = m_font;
    e->bold = m_bold;
    e->color = m_color;
    e->fill = m_fill;
    e->line_color = m_line;
    e->line_width = m_lw;
    e->bullet = m_bullet;
    e->number = m_number;
    e->para = m_para;
    return e;
}

/* ---------------- public API ---------------- */
Presentation *create_presentation(void) {
    Presentation *d = calloc(1, sizeof(Presentation));
    if (d) { d->sw = 9144000L; d->sh = 6858000L; }
    return d;
}

Slide *add_slide(Presentation *deck) {
    Slide *s = calloc(1, sizeof(Slide));
    if (!s) return NULL;
    if (deck->slides) deck->last_slide->next = s;
    else deck->slides = s;
    deck->last_slide = s;
    s->id = ++deck->slide_count;
    s->sldId = 255 + s->id;          /* first slide gets 256 */
    return s;
}

static void slide_add(Slide *s, Element *e) {
    if (s->last) s->last->next = e; else s->elements = e;
    s->last = e;
    e->id = 1 + ++s->count;          /* group is 1, shapes start at 2 */
}

Element *put_title(Slide *s, const char *text) {
    Element *e = el_new(0, 0, text);
    if (e) slide_add(s, e);
    return e;
}
Element *put_textbox(Slide *s, const char *text) {
    Element *e = el_new(1, 0, text);
    if (e) slide_add(s, e);
    return e;
}
Element *put_shape(Slide *s, int shape, const char *text) {
    Element *e = el_new(2, shape, text);
    if (e) slide_add(s, e);
    return e;
}
Element *put_image(Slide *s, const char *path, const char *fb) {
    Element *e = el_new(3, 0, NULL);
    if (!e) return NULL;
    e->img_path = dup_s(path);
    store_ext(e);
    if (e->img_is_svg && fb && *fb) e->img_fb = dup_s(fb);
    slide_add(s, e);
    return e;
}
Element *put_table(Slide *s, int rows, int cols) {
    if (rows < 1) rows = 1;
    if (cols < 1) cols = 1;
    Element *e = el_new(4, 0, NULL);
    if (!e) return NULL;
    e->rows = rows;
    e->cols = cols;
    e->cell = calloc((size_t)rows, sizeof(char **));
    for (int r = 0; r < rows; r++) e->cell[r] = calloc((size_t)cols, sizeof(char *));
    slide_add(s, e);
    return e;
}
void table_set(Element *e, int r, int c, const char *text) {
    if (!e || e->kind != 4) return;
    if (r < 0 || r >= e->rows || c < 0 || c >= e->cols) return;
    free(e->cell[r][c]);
    e->cell[r][c] = dup_s(text ? text : "");
}
Element *put_chart(Slide *s, int kind) {
    Element *e = el_new(5, 0, NULL);
    if (!e) return NULL;
    e->chart_kind = kind;
    e->ccaps = e->cvaps = 4;
    e->cats = calloc((size_t)e->ccaps, sizeof(char *));
    e->vals = calloc((size_t)e->cvaps, sizeof(long));
    slide_add(s, e);
    return e;
}
void chart_add_cat(Element *e, const char *cat) {
    if (!e || e->kind != 5) return;
    if (e->ncats >= e->ccaps) {
        e->ccaps *= 2;
        e->cats = realloc(e->cats, (size_t)e->ccaps * sizeof(char *));
    }
    e->cats[e->ncats++] = dup_s(cat ? cat : "");
}
void chart_add_val(Element *e, long v) {
    if (!e || e->kind != 5) return;
    if (e->nvals >= e->cvaps) {
        e->cvaps *= 2;
        e->vals = realloc(e->vals, (size_t)e->cvaps * sizeof(long));
    }
    e->vals[e->nvals++] = v;
}
void chart_title(Element *e, const char *title) {
    if (!e || e->kind != 5) return;
    free(e->ctitle);
    e->ctitle = dup_s(title ? title : "");
}

/* ---------------- serializers (each returns malloc'd XML) ---------------- */
static const char *prst_name(int shape) {
    switch (shape) {
        case SHAPE_ROUND_RECT: return "roundRect";
        case SHAPE_ELLIPSE: return "ellipse";
        case SHAPE_TRIANGLE: return "triangle";
        case SHAPE_DIAMOND: return "diamond";
        case SHAPE_HEXAGON: return "hexagon";
        case SHAPE_STAR5: return "star5";
        case SHAPE_HEART: return "heart";
        default: return "rect";
    }
}

typedef struct {
    int b, i;
    unsigned c;
    int cset;
    char fbuf[64];
    int fset;
} RunSt;

static void flush_run(SB *out, Element *e, RunSt *st, const char *buf, size_t len) {
    if (!len) return;
    sb_str(out, "<a:r><a:rPr lang=\"en-US\" sz=\"");
    sb_num(out, (long)e->fsz * 100);
    sb_str(out, "\"");
    if (st->b) sb_str(out, " b=\"1\"");
    if (st->i) sb_str(out, " i=\"1\"");
    sb_str(out, "><a:solidFill><a:srgbClr val=\"");
    sb_hex(out, st->cset ? st->c : e->rgb);
    sb_str(out, "\"/></a:solidFill>");
    const char *fn = st->fset ? st->fbuf : e->font;
    if (fn && *fn) { sb_str(out, "<a:latin typeface=\""); sb_esc(out, fn); sb_str(out, "\"/>"); }
    if (e->link_rid) {
        sb_str(out, "<a:hlinkClick r:id=\"rId");
        sb_num(out, e->link_rid);
        sb_str(out, "\"/>");
    }
    sb_str(out, "</a:rPr><a:t>");
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)buf[i];
        switch (ch) {
            case '&': sb_str(out, "&amp;"); break;
            case '<': sb_str(out, "&lt;"); break;
            case '>': sb_str(out, "&gt;"); break;
            default: sb_c(out, (char)ch);
        }
    }
    sb_str(out, "</a:t></a:r>");
}

static void sb_text(SB *out, Element *e, const char *t) {
    RunSt st;
    st.b = e->bld; st.i = 0; st.c = e->rgb; st.cset = 0; st.fset = 0; st.fbuf[0] = 0;
    const char *start = t, *p = t;
    while (*p) {
        if (p[0] == '[') {
            const char *close = strchr(p, ']');
            if (!close) { p++; continue; }
            flush_run(out, e, &st, start, (size_t)(p - start));
            size_t tlen = (size_t)(close - p - 1);
            if (tlen > 62) tlen = 62;
            char tag[64];
            memcpy(tag, p + 1, tlen); tag[tlen] = 0;
            if (!strcmp(tag, "b")) st.b = 1;
            else if (!strcmp(tag, "/b")) st.b = 0;
            else if (!strcmp(tag, "i")) st.i = 1;
            else if (!strcmp(tag, "/i")) st.i = 0;
            else if (!strncmp(tag, "c=", 2)) { st.c = parse_hex(tag + 2); st.cset = 1; }
            else if (!strcmp(tag, "/c")) st.cset = 0;
            else if (!strncmp(tag, "f=", 2)) { snprintf(st.fbuf, sizeof st.fbuf, "%s", tag + 2); st.fset = 1; }
            else if (!strcmp(tag, "/f")) st.fset = 0;
            start = close + 1;
            p = close + 1;
        } else if (*p == '\n') {
            flush_run(out, e, &st, start, (size_t)(p - start));
            sb_str(out, "<a:br/>");
            p++;
            start = p;
        } else p++;
    }
    flush_run(out, e, &st, start, (size_t)(p - start));
}

static void sb_paras(SB *out, Element *e) {
    for (int i = 0; i < e->nparas; i++) {
        Para *p = &e->paras[i];
        sb_str(out, "<a:p>");
        if (p->bullet || e->lspc) {
            sb_str(out, "<a:pPr");
            if (p->bullet) {
                long lvl = e->bu_lvl;
                if (lvl < 0) lvl = 0;
                if (lvl > 4) lvl = 4;
                long base = 342900L * (lvl + 1);
                sb_str(out, " marL=\"");
                sb_num(out, base);
                sb_str(out, "\" indent=\"-");
                sb_num(out, base);
                sb_str(out, "\"");
            }
            sb_str(out, ">");
            if (e->lspc) {
                sb_str(out, "<a:lnSpc><a:spcPct val=\"");
                sb_num(out, (long)e->lspc * 1000);
                sb_str(out, "\"/></a:lnSpc>");
            }
            if (e->has_bu_clr) {
                sb_str(out, "<a:buClr><a:srgbClr val=\"");
                sb_hex(out, e->bu_clr);
                sb_str(out, "\"/></a:buClr>");
            }
            if (p->bullet == 2) sb_str(out, "<a:buAutoNum type=\"arabicPeriod\"/>");
            else if (p->bullet == 1) {
                sb_str(out, "<a:buChar char=\"");
                sb_str(out, e->bu_char ? e->bu_char : "\u2022");
                sb_str(out, "\"/>");
            }
            sb_str(out, "</a:pPr>");
        }
        sb_text(out, e, p->text);
        sb_str(out, "</a:p>");
    }
}

static void sb_txbody(SB *out, Element *e) {
    sb_str(out, "<p:txBody><a:bodyPr/><a:lstStyle/>");
    if (e->nparas == 0)
        sb_str(out, "<a:p><a:endParaRPr lang=\"en-US\"/></a:p>");
    else
        sb_paras(out, e);
    sb_str(out, "</p:txBody>");
}

static void sb_nv(SB *out, Element *e) {
    sb_str(out, "<p:nvSpPr><p:cNvPr id=\"");
    sb_num(out, e->id);
    sb_str(out, "\" name=\"shape");
    sb_num(out, e->id);
    sb_str(out, "\"");
    if (e->kind == 0) sb_str(out, "><a:ph type=\"title\"/></p:cNvPr>");
    else sb_str(out, "/>");
    sb_str(out, "<p:cNvSpPr");
    if (e->kind == 1) sb_str(out, " txBox=\"1\"");
    sb_str(out, "/><p:nvPr/></p:nvSpPr>");
}

static void sb_sppr(SB *out, Element *e) {
    sb_str(out, "<p:spPr><a:xfrm");
    if (e->rot) {
        sb_str(out, " rot=\"");
        sb_num(out, (long)e->rot * 60000);
        sb_str(out, "\"");
    }
    sb_str(out, "><a:off x=\"");
    sb_num(out, e->x * PX); sb_str(out, "\" y=\"");
    sb_num(out, e->y * PX); sb_str(out, "\"/>");
    sb_str(out, "<a:ext cx=\"");
    sb_num(out, e->w * PX); sb_str(out, "\" cy=\"");
    sb_num(out, e->h * PX); sb_str(out, "\"/>");
    sb_str(out, "</a:xfrm>");
    if (e->kind == 2) {
        sb_str(out, "<a:prstGeom prst=\"");
        sb_str(out, prst_name(e->shape));
        sb_str(out, "\"><a:avLst/></a:prstGeom>");
        if (e->has_grad) {
            sb_str(out, "<a:gradFill rotWithShape=\"1\"><a:gsLst>");
            sb_str(out, "<a:gs pos=\"0\">"); sb_clr(out, e->grad1, e->fill_a); sb_str(out, "</a:gs>");
            sb_str(out, "<a:gs pos=\"100000\">"); sb_clr(out, e->grad2, e->fill_a); sb_str(out, "</a:gs>");
            sb_str(out, "</a:gsLst><a:lin ang=\"5400000\" scaled=\"0\"/></a:gradFill>");
        } else if (e->has_fill) {
            sb_str(out, "<a:solidFill>"); sb_clr(out, e->fillc, e->fill_a); sb_str(out, "</a:solidFill>");
        } else sb_str(out, "<a:noFill/>");
        if (e->has_line) {
            sb_str(out, "<a:ln w=\"");
            sb_num(out, (long)e->line_w * 12700);
            sb_str(out, "\"><a:solidFill>"); sb_clr(out, e->line, e->line_a); sb_str(out, "</a:solidFill></a:ln>");
        } else sb_str(out, "<a:ln><a:noFill/></a:ln>");
    }
    sb_str(out, "</p:spPr>");
}

static void sb_pic(SB *out, Element *e) {
    sb_str(out, "<p:pic><p:nvPicPr><p:cNvPr id=\"");
    sb_num(out, e->id);
    sb_str(out, "\" name=\"Picture ");
    sb_num(out, e->id);
    sb_str(out, "\"><p:descr>Picture</p:descr></p:cNvPr>");
    sb_str(out, "<p:cNvPicPr><a:picLocks noChangeAspect=\"1\"/></p:cNvPicPr>");
    sb_str(out, "<p:nvPr/></p:nvPicPr>");
    sb_str(out, "<p:blipFill><a:blip r:embed=\"rId");
    sb_num(out, e->img_rid);
    int mods = e->grayscl || e->img_fb_rid;
    if (mods) sb_str(out, "\">");
    else sb_str(out, "\"/>");
    if (e->grayscl) sb_str(out, "<a:effectLst><a:grayscl/></a:effectLst>");
    if (e->img_fb_rid) {
        sb_str(out, "<a:extLst><a:ext uri=\"{96DAC541-7B7A-43D3-8B79-37D633B846F1}\">");
        sb_str(out, "<asvg:svgBlip xmlns:asvg=\"http://schemas.microsoft.com/office/drawing/2016/SVG/main\" r:embed=\"rId");
        sb_num(out, e->img_fb_rid);
        sb_str(out, "\"/></a:ext></a:extLst>");
    }
    if (mods) sb_str(out, "</a:blip>");
    sb_str(out, "<a:stretch><a:fillRect/></a:stretch></p:blipFill>");
    sb_str(out, "<p:spPr><a:xfrm");
    if (e->rot) {
        sb_str(out, " rot=\"");
        sb_num(out, (long)e->rot * 60000);
        sb_str(out, "\"");
    }
    sb_str(out, "><a:off x=\"");
    sb_num(out, e->x * PX); sb_str(out, "\" y=\"");
    sb_num(out, e->y * PX); sb_str(out, "\"/>");
    sb_str(out, "<a:ext cx=\"");
    sb_num(out, e->w * PX); sb_str(out, "\" cy=\"");
    sb_num(out, e->h * PX); sb_str(out, "\"/>");
    sb_str(out, "</a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr></p:pic>");
}

static void sb_clr(SB *out, unsigned v, int alpha) {
    sb_str(out, "<a:srgbClr val=\"");
    sb_hex(out, v);
    if (alpha > 0 && alpha < 100) {
        sb_str(out, "\"><a:alpha val=\"");
        sb_num(out, (long)alpha * 1000);
        sb_str(out, "\"/></a:srgbClr>");
    } else sb_str(out, "\"/>");
}

static void sb_cell(SB *out, Element *e, int r, int c) {
    sb_str(out, "<a:tc><a:txBody><a:bodyPr/><a:lstStyle/><a:p><a:r><a:rPr lang=\"en-US\" sz=\"1400\"><a:solidFill><a:srgbClr val=\"333333\"/></a:solidFill></a:rPr><a:t>");
    sb_esc(out, e->cell[r][c] ? e->cell[r][c] : "");
    sb_str(out, "</a:t></a:r></a:p></a:txBody><a:tcPr/></a:tc>");
}
static void sb_table(SB *out, Element *e) {
    long W = e->w * PX, H = e->h * PX;
    long cw = W / e->cols, rh = H / e->rows;
    sb_str(out, "<p:graphicFrame><p:nvGraphicFramePr><p:cNvPr id=\"");
    sb_num(out, e->id);
    sb_str(out, "\" name=\"Table ");
    sb_num(out, e->id);
    sb_str(out, "\"/><p:cNvGraphicFramePr/><p:nvPr/></p:nvGraphicFramePr>");
    sb_str(out, "<p:xfrm");
    if (e->rot) { sb_str(out, " rot=\""); sb_num(out, (long)e->rot * 60000); sb_str(out, "\""); }
    sb_str(out, "><a:off x=\"");
    sb_num(out, e->x * PX); sb_str(out, "\" y=\"");
    sb_num(out, e->y * PX); sb_str(out, "\"/>");
    sb_str(out, "<a:ext cx=\"");
    sb_num(out, W); sb_str(out, "\" cy=\"");
    sb_num(out, H); sb_str(out, "\"/>");
    sb_str(out, "</p:xfrm>");
    sb_str(out, "<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/table\"><a:tbl><a:tblPr firstRow=\"1\" bandRow=\"0\"/><a:tblGrid>");
    for (int c = 0; c < e->cols; c++) { sb_str(out, "<a:gridCol w=\""); sb_num(out, cw); sb_str(out, "\"/>"); }
    sb_str(out, "</a:tblGrid>");
    for (int r = 0; r < e->rows; r++) {
        sb_str(out, "<a:tr h=\"");
        sb_num(out, rh);
        sb_str(out, "\">");
        for (int c = 0; c < e->cols; c++) sb_cell(out, e, r, c);
        sb_str(out, "</a:tr>");
    }
    sb_str(out, "</a:tbl></a:graphicData></a:graphic></p:graphicFrame>");
}

static void sb_chart(SB *out, Element *e) {
    sb_str(out, "<p:graphicFrame><p:nvGraphicFramePr><p:cNvPr id=\"");
    sb_num(out, e->id);
    sb_str(out, "\" name=\"Chart ");
    sb_num(out, e->id);
    sb_str(out, "\"/><p:cNvGraphicFramePr/><p:nvPr/></p:nvGraphicFramePr>");
    sb_str(out, "<p:xfrm");
    if (e->rot) { sb_str(out, " rot=\""); sb_num(out, (long)e->rot * 60000); sb_str(out, "\""); }
    sb_str(out, "><a:off x=\"");
    sb_num(out, e->x * PX); sb_str(out, "\" y=\"");
    sb_num(out, e->y * PX); sb_str(out, "\"/>");
    sb_str(out, "<a:ext cx=\"");
    sb_num(out, e->w * PX); sb_str(out, "\" cy=\"");
    sb_num(out, e->h * PX); sb_str(out, "\"/>");
    sb_str(out, "</p:xfrm>");
    sb_str(out, "<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/chart\">");
    sb_str(out, "<c:chart xmlns:c=\"http://schemas.openxmlformats.org/drawingml/2006/chart\" r:id=\"rId");
    sb_num(out, e->chart_rid);
    sb_str(out, "\"/></a:graphicData></a:graphic></p:graphicFrame>");
}

static void sb_shape(SB *out, Element *e) {
    if (e->kind == 3) { sb_pic(out, e); return; }
    if (e->kind == 4) { sb_table(out, e); return; }
    if (e->kind == 5) { sb_chart(out, e); return; }
    sb_str(out, "<p:sp>");
    sb_nv(out, e);
    sb_sppr(out, e);
    if (e->nparas > 0 || e->kind != 2) sb_txbody(out, e);
    sb_str(out, "</p:sp>");
}

static const char *SPTREE_HDR =
    "<p:spTree><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/>"
    "<p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
    "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/>"
    "<a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/>"
    "<a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>";

static char *slide_xml(Slide *s) {
    SB b = {0};
    sb_str(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
    sb_str(&b, "<p:sld xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"><p:cSld>");
    if (s->has_bg) {
        sb_str(&b, "<p:bg><p:bgPr><a:solidFill><a:srgbClr val=\"");
        sb_hex(&b, s->bg);
        sb_str(&b, "\"/></a:solidFill><a:effectLst/></p:bgPr></p:bg>");
    }
    sb_str(&b, SPTREE_HDR);
    for (Element *e = s->elements; e; e = e->next) sb_shape(&b, e);
    sb_str(&b, "</p:spTree></p:cSld><p:clrMapOvr><a:overrideClrMapping/></p:clrMapOvr>");
    if (s->has_dur || s->trans) {
        sb_str(&b, "<p:transition spd=\"medium\" advClick=\"0\">");
        if (s->trans == 1) sb_str(&b, "<p:fade/>");
        else if (s->trans == 2) sb_str(&b, "<p:wipe dir=\"l\"/>");
        if (s->has_dur) {
            sb_str(&b, "<p:advTm val=\"");
            sb_num(&b, s->dur_ms);
            sb_str(&b, "\"/>");
        }
        sb_str(&b, "</p:transition>");
    }
    sb_str(&b, "</p:sld>");
    return sb_done(&b);
}

static const char *REL_PKG =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";

static char *slide_rels(Slide *s) {
    SB b = {0};
    sb_str(&b, REL_PKG);
    sb_str(&b, "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideLayout\" Target=\"../slideLayouts/slideLayout1.xml\"/>");
    for (Element *e = s->elements; e; e = e->next) {
        if (e->kind == 3) {
            sb_str(&b, "<Relationship Id=\"rId");
            sb_num(&b, e->img_rid);
            sb_str(&b, "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"../media/image");
            sb_num(&b, e->img_no);
            sb_str(&b, ".");
            sb_str(&b, e->img_ext);
            sb_str(&b, "\"/>");
            if (e->img_fb_rid) {
                sb_str(&b, "<Relationship Id=\"rId");
                sb_num(&b, e->img_fb_rid);
                sb_str(&b, "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"../media/image");
                sb_num(&b, e->img_fb_no);
                sb_str(&b, ".png\"/>");
            }
        }
        if (e->link_rid) {
            sb_str(&b, "<Relationship Id=\"rId");
            sb_num(&b, e->link_rid);
            sb_str(&b, "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/hyperlink\" Target=\"");
            sb_esc(&b, e->link ? e->link : "");
            sb_str(&b, "\" TargetMode=\"External\"/>");
        }
        if (e->kind == 5) {
            sb_str(&b, "<Relationship Id=\"rId");
            sb_num(&b, e->chart_rid);
            sb_str(&b, "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/chart\" Target=\"../charts/chart");
            sb_num(&b, e->chart_no);
            sb_str(&b, ".xml\"/>");
        }
    }
    if (s->notes_rid) {
        sb_str(&b, "<Relationship Id=\"rId");
        sb_num(&b, s->notes_rid);
        sb_str(&b, "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/notesSlide\" Target=\"../notesSlides/notesSlide");
        sb_num(&b, s->id);
        sb_str(&b, ".xml\"/>");
    }
    sb_str(&b, "</Relationships>");
    return sb_done(&b);
}

static char *presentation_xml(Presentation *deck) {
    SB b = {0};
    sb_str(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
    sb_str(&b, "<p:presentation xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"><p:sldMasterIdLst><p:sldMasterId id=\"2147483648\" r:id=\"rId1\"/></p:sldMasterIdLst><p:sldIdLst>");
    for (Slide *s = deck->slides; s; s = s->next) {
        sb_str(&b, "<p:sldId id=\"");
        sb_num(&b, s->sldId);
        sb_str(&b, "\" r:id=\"rId");
        sb_num(&b, s->id + 1);
        sb_str(&b, "\"/>");
    }
    sb_str(&b, "</p:sldIdLst>");
    sb_str(&b, "<p:sldSz cx=\"");
    sb_num(&b, deck->sw);
    sb_str(&b, "\" cy=\"");
    sb_num(&b, deck->sh);
    sb_str(&b, "\"/>");
    sb_str(&b, "<p:notesSz cx=\"6858000\" cy=\"9144000\"/>");
    sb_str(&b, "</p:presentation>");
    return sb_done(&b);
}

static char *presentation_rels(Presentation *deck) {
    SB b = {0};
    sb_str(&b, REL_PKG);
    sb_str(&b, "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideMaster\" Target=\"slideMasters/slideMaster1.xml\"/>");
    for (Slide *s = deck->slides; s; s = s->next) {
        sb_str(&b, "<Relationship Id=\"rId");
        sb_num(&b, s->id + 1);
        sb_str(&b, "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slide\" Target=\"slides/slide");
        sb_num(&b, s->id);
        sb_str(&b, ".xml\"/>");
    }
    sb_str(&b, "</Relationships>");
    return sb_done(&b);
}

static char *content_types(Presentation *deck) {
    SB b = {0};
    sb_str(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
    sb_str(&b, "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">");
    sb_str(&b, "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>");
    sb_str(&b, "<Default Extension=\"xml\" ContentType=\"application/xml\"/>");
    sb_str(&b, "<Default Extension=\"svg\" ContentType=\"image/svg+xml\"/>");
    sb_str(&b, "<Default Extension=\"png\" ContentType=\"image/png\"/>");
    sb_str(&b, "<Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>");
    sb_str(&b, "<Default Extension=\"gif\" ContentType=\"image/gif\"/>");
    sb_str(&b, "<Default Extension=\"xlsx\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet\"/>");
    sb_str(&b, "<Override PartName=\"/ppt/presentation.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.presentation.main+xml\"/>");
    sb_str(&b, "<Override PartName=\"/ppt/slideMasters/slideMaster1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slideMaster+xml\"/>");
    sb_str(&b, "<Override PartName=\"/ppt/slideLayouts/slideLayout1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slideLayout+xml\"/>");
    for (Slide *s = deck->slides; s; s = s->next) {
        sb_str(&b, "<Override PartName=\"/ppt/slides/slide");
        sb_num(&b, s->id);
        sb_str(&b, ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slide+xml\"/>");
        if (s->notes) {
            sb_str(&b, "<Override PartName=\"/ppt/notesSlides/notesSlide");
            sb_num(&b, s->id);
            sb_str(&b, ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.notesSlide+xml\"/>");
        }
        for (Element *e = s->elements; e; e = e->next) {
            if (e->kind != 5) continue;
            sb_str(&b, "<Override PartName=\"/ppt/charts/chart");
            sb_num(&b, e->chart_no);
            sb_str(&b, ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.drawingml.chart+xml\"/>");
        }
    }
    sb_str(&b, "<Override PartName=\"/ppt/theme/theme1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.theme+xml\"/>");
    sb_str(&b, "</Types>");
    return sb_done(&b);
}

static char *root_rels(void) {
    SB b = {0};
    sb_str(&b, REL_PKG);
    sb_str(&b, "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"ppt/presentation.xml\"/></Relationships>");
    return sb_done(&b);
}

static char *master_rels(void) {
    SB b = {0};
    sb_str(&b, REL_PKG);
    sb_str(&b, "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/theme\" Target=\"../theme/theme1.xml\"/>");
    sb_str(&b, "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideLayout\" Target=\"../slideLayouts/slideLayout1.xml\"/></Relationships>");
    return sb_done(&b);
}

static char *layout_rels(void) {
    SB b = {0};
    sb_str(&b, REL_PKG);
    sb_str(&b, "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideMaster\" Target=\"../slideMasters/slideMaster1.xml\"/></Relationships>");
    return sb_done(&b);
}

static const char *CLR_MAP =
    " bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\""
    " accent1=\"accent1\" accent2=\"accent2\" accent3=\"accent3\""
    " accent4=\"accent4\" accent5=\"accent5\" accent6=\"accent6\""
    " hlink=\"hlink\" folHlink=\"folHlink\"";

static char *master_xml(void) {
    SB b = {0};
    sb_str(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
    sb_str(&b, "<p:sldMaster xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\">");
    sb_str(&b, "<p:cSld><p:bg><p:bgPr><a:solidFill><a:srgbClr val=\"FFFFFF\"/></a:solidFill><a:effectLst/></p:bgPr></p:bg>");
    sb_str(&b, SPTREE_HDR);
    sb_str(&b, "</p:spTree></p:cSld>");
    sb_str(&b, "<p:clrMap"); sb_str(&b, CLR_MAP); sb_str(&b, "/>");
    sb_str(&b, "<p:sldLayoutIdLst><p:sldLayoutId id=\"1\" r:id=\"rId2\"/></p:sldLayoutIdLst>");
    sb_str(&b, "</p:sldMaster>");
    return sb_done(&b);
}

static char *layout_xml(void) {
    SB b = {0};
    sb_str(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
    sb_str(&b, "<p:sldLayout xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\" type=\"blank\">");
    sb_str(&b, "<p:cSld>");
    sb_str(&b, SPTREE_HDR);
    sb_str(&b, "</p:spTree></p:cSld>");
    sb_str(&b, "<p:clrMap"); sb_str(&b, CLR_MAP); sb_str(&b, "/>");
    sb_str(&b, "</p:sldLayout>");
    return sb_done(&b);
}

static char *theme_xml(void) {
    SB b = {0};
    sb_str(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
    sb_str(&b, "<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" name=\"Theme\"><a:themeElements>");
    sb_str(&b, "<a:clrScheme name=\"Office\">");
    sb_str(&b, "<a:dk1><a:srgbClr val=\"000000\"/></a:dk1><a:lt1><a:srgbClr val=\"FFFFFF\"/></a:lt1>");
    sb_str(&b, "<a:dk2><a:srgbClr val=\"1F497D\"/></a:dk2><a:lt2><a:srgbClr val=\"EEECE1\"/></a:lt2>");
    sb_str(&b, "<a:accent1><a:srgbClr val=\"4F81BD\"/></a:accent1><a:accent2><a:srgbClr val=\"C0504D\"/></a:accent2>");
    sb_str(&b, "<a:accent3><a:srgbClr val=\"9BBB59\"/></a:accent3><a:accent4><a:srgbClr val=\"8064A2\"/></a:accent4>");
    sb_str(&b, "<a:accent5><a:srgbClr val=\"4BACC6\"/></a:accent5><a:accent6><a:srgbClr val=\"F79646\"/></a:accent6>");
    sb_str(&b, "<a:hlink><a:srgbClr val=\"0000FF\"/></a:hlink><a:folHlink><a:srgbClr val=\"800080\"/></a:folHlink>");
    sb_str(&b, "</a:clrScheme>");
    sb_str(&b, "<a:fontScheme name=\"Office\"><a:majorFont><a:latin typeface=\"Calibri\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:majorFont><a:minorFont><a:latin typeface=\"Calibri\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:minorFont></a:fontScheme>");
    sb_str(&b, "<a:fmtScheme name=\"Office\">");
    sb_str(&b, "<a:fillStyleLst>");
    sb_str(&b, "<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>");
    sb_str(&b, "<a:gradFill rotWithShape=\"1\"><a:gsLst><a:gs pos=\"0\"><a:schemeClr val=\"phClr\"><a:tint val=\"50000\"/><a:satMod val=\"300000\"/></a:schemeClr></a:gs><a:gs pos=\"35000\"><a:schemeClr val=\"phClr\"><a:tint val=\"37000\"/><a:satMod val=\"300000\"/></a:schemeClr></a:gs><a:gs pos=\"100000\"><a:schemeClr val=\"phClr\"><a:tint val=\"15000\"/><a:satMod val=\"350000\"/></a:schemeClr></a:gs></a:gsLst><a:lin ang=\"16200000\" scaled=\"1\"/></a:gradFill>");
    sb_str(&b, "<a:gradFill rotWithShape=\"1\"><a:gsLst><a:gs pos=\"0\"><a:schemeClr val=\"phClr\"><a:shade val=\"51000\"/><a:satMod val=\"130000\"/></a:schemeClr></a:gs><a:gs pos=\"80000\"><a:schemeClr val=\"phClr\"><a:shade val=\"93000\"/><a:satMod val=\"130000\"/></a:schemeClr></a:gs><a:gs pos=\"100000\"><a:schemeClr val=\"phClr\"><a:shade val=\"94000\"/><a:satMod val=\"135000\"/></a:schemeClr></a:gs></a:gsLst><a:lin ang=\"16200000\" scaled=\"0\"/></a:gradFill>");
    sb_str(&b, "</a:fillStyleLst>");
    sb_str(&b, "<a:lnStyleLst>");
    sb_str(&b, "<a:ln w=\"9525\" cap=\"flat\" cmpd=\"sng\" algn=\"ctr\"><a:solidFill><a:schemeClr val=\"phClr\"><a:shade val=\"95000\"/><a:satMod val=\"105000\"/></a:schemeClr></a:solidFill><a:prstDash val=\"solid\"/></a:ln>");
    sb_str(&b, "<a:ln w=\"25400\" cap=\"flat\" cmpd=\"sng\" algn=\"ctr\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill><a:prstDash val=\"solid\"/></a:ln>");
    sb_str(&b, "<a:ln w=\"38100\" cap=\"flat\" cmpd=\"sng\" algn=\"ctr\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill><a:prstDash val=\"solid\"/></a:ln>");
    sb_str(&b, "</a:lnStyleLst>");
    sb_str(&b, "<a:effectStyleLst>");
    sb_str(&b, "<a:effectStyle><a:effectLst><a:outerShdw blurRad=\"40000\" dist=\"20000\" dir=\"5400000\" rotWithShape=\"0\"><a:srgbClr val=\"000000\"><a:alpha val=\"38000\"/></a:srgbClr></a:outerShdw></a:effectLst></a:effectStyle>");
    sb_str(&b, "<a:effectStyle><a:effectLst><a:outerShdw blurRad=\"40000\" dist=\"23000\" dir=\"5400000\" rotWithShape=\"0\"><a:srgbClr val=\"000000\"><a:alpha val=\"35000\"/></a:srgbClr></a:outerShdw></a:effectLst></a:effectStyle>");
    sb_str(&b, "<a:effectStyle><a:effectLst><a:outerShdw blurRad=\"40000\" dist=\"23000\" dir=\"5400000\" rotWithShape=\"0\"><a:srgbClr val=\"000000\"><a:alpha val=\"35000\"/></a:srgbClr></a:outerShdw></a:effectLst></a:effectStyle>");
    sb_str(&b, "</a:effectStyleLst>");
    sb_str(&b, "<a:bgFillStyleLst>");
    sb_str(&b, "<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>");
    sb_str(&b, "<a:gradFill rotWithShape=\"1\"><a:gsLst><a:gs pos=\"0\"><a:schemeClr val=\"phClr\"><a:tint val=\"40000\"/><a:satMod val=\"350000\"/></a:schemeClr></a:gs><a:gs pos=\"40000\"><a:schemeClr val=\"phClr\"><a:tint val=\"45000\"/><a:shade val=\"99000\"/><a:satMod val=\"350000\"/></a:schemeClr></a:gs><a:gs pos=\"100000\"><a:schemeClr val=\"phClr\"><a:shade val=\"20000\"/><a:satMod val=\"255000\"/></a:schemeClr></a:gs></a:gsLst><a:path path=\"circle\"><a:fillToRect l=\"50000\" t=\"-80000\" r=\"50000\" b=\"180000\"/></a:path></a:gradFill>");
    sb_str(&b, "<a:gradFill rotWithShape=\"1\"><a:gsLst><a:gs pos=\"0\"><a:schemeClr val=\"phClr\"><a:tint val=\"80000\"/><a:satMod val=\"300000\"/></a:schemeClr></a:gs><a:gs pos=\"100000\"><a:schemeClr val=\"phClr\"><a:shade val=\"30000\"/><a:satMod val=\"200000\"/></a:schemeClr></a:gs></a:gsLst><a:path path=\"circle\"><a:fillToRect l=\"50000\" t=\"50000\" r=\"50000\" b=\"50000\"/></a:path></a:gradFill>");
    sb_str(&b, "</a:bgFillStyleLst>");
    sb_str(&b, "</a:fmtScheme></a:themeElements><a:objectDefaults/><a:extraClrSchemeLst/></a:theme>");
    return sb_done(&b);
}

static char *notes_xml(Slide *s) {
    SB b = {0};
    sb_str(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
    sb_str(&b, "<p:notes xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"><p:cSld><p:spTree><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>");
    sb_str(&b, "<p:sp><p:nvSpPr><p:cNvPr id=\"2\" name=\"Notes Placeholder 2\"/><p:cNvSpPr/><p:nvPr/></p:nvSpPr><p:spPr/><p:txBody><a:bodyPr/><a:lstStyle/><a:p><a:r><a:rPr lang=\"en-US\" sz=\"1400\"/><a:t>");
    sb_esc(&b, s->notes ? s->notes : "");
    sb_str(&b, "</a:t></a:r></a:p></p:txBody></p:sp>");
    sb_str(&b, "</p:spTree></p:cSld><p:clrMapOvr><a:overrideClrMapping/></p:clrMapOvr></p:notes>");
    return sb_done(&b);
}
static char *notes_rels(int id) {
    SB b = {0};
    sb_str(&b, REL_PKG);
    sb_str(&b, "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slide\" Target=\"../slides/slide");
    sb_num(&b, (long)id);
    sb_str(&b, ".xml\"/></Relationships>");
    return sb_done(&b);
}

static char *xlsx_ct(void) {
    return dup_s("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/><Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/><Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/></Types>");
}
static char *xlsx_rootrels(void) {
    return dup_s("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>");
}
static char *xlsx_workbook(void) {
    return dup_s("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets><sheet name=\"Sheet1\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>");
}
static char *xlsx_wbrels(void) {
    return dup_s("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/></Relationships>");
}
static char *xlsx_sheet(int nvals, const long *vals) {
    SB b = {0};
    sb_str(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>");
    sb_str(&b, "<row r=\"1\"><c r=\"A1\" t=\"inlineStr\"><is><t>Series1</t></is></c></row>");
    for (int i = 0; i < nvals; i++) {
        sb_str(&b, "<row r=\"");
        sb_num(&b, (long)(i + 2));
        sb_str(&b, "\"><c r=\"A");
        sb_num(&b, (long)(i + 2));
        sb_str(&b, "\" t=\"inlineStr\"><is><t>Cat ");
        sb_num(&b, (long)i);
        sb_str(&b, "</t></is></c><c r=\"B");
        sb_num(&b, (long)(i + 2));
        sb_str(&b, "\"><v>");
        sb_num(&b, vals[i]);
        sb_str(&b, "</v></c></row>");
    }
    sb_str(&b, "</sheetData></worksheet>");
    return sb_done(&b);
}
static void *write_xlsx_mem(Element *e, size_t *outlen) {
    mz_zip_archive z;
    char *s;
    void *buf;
    size_t size;
    memset(&z, 0, sizeof z);
    if (!mz_zip_writer_init_heap(&z, 0, 2048)) return NULL;
    s = xlsx_ct(); mz_zip_writer_add_mem(&z, "[Content_Types].xml", s, strlen(s), MZ_DEFAULT_COMPRESSION); free(s);
    s = xlsx_rootrels(); mz_zip_writer_add_mem(&z, "_rels/.rels", s, strlen(s), MZ_DEFAULT_COMPRESSION); free(s);
    s = xlsx_workbook(); mz_zip_writer_add_mem(&z, "xl/workbook.xml", s, strlen(s), MZ_DEFAULT_COMPRESSION); free(s);
    s = xlsx_wbrels(); mz_zip_writer_add_mem(&z, "xl/_rels/workbook.xml.rels", s, strlen(s), MZ_DEFAULT_COMPRESSION); free(s);
    int n = e->nvals < e->ncats ? e->nvals : e->ncats;
    s = xlsx_sheet(n, e->vals); mz_zip_writer_add_mem(&z, "xl/worksheets/sheet1.xml", s, strlen(s), MZ_DEFAULT_COMPRESSION); free(s);
    if (!mz_zip_writer_finalize_heap_archive(&z, &buf, &size)) { mz_zip_writer_end(&z); return NULL; }
    mz_zip_writer_end(&z);
    *outlen = size;
    return buf;
}

static char *chart_part(Element *e) {
    SB b = {0};
    int n = e->nvals < e->ncats ? e->nvals : e->ncats;
    char cref[32], vref[32];
    snprintf(cref, sizeof cref, "Sheet1!$A$2:$A%d", n + 1);
    snprintf(vref, sizeof vref, "Sheet1!$B$2:$B%d", n + 1);
    sb_str(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
    sb_str(&b, "<c:chartSpace xmlns:c=\"http://schemas.openxmlformats.org/drawingml/2006/chart\" xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><c:chart>");
    if (e->ctitle && *e->ctitle) {
        sb_str(&b, "<c:title><c:tx><c:rich><a:bodyPr/><a:lstStyle/><a:p><a:r><a:rPr lang=\"en-US\" sz=\"1400\"/><a:t>");
        sb_esc(&b, e->ctitle);
        sb_str(&b, "</a:t></a:r></a:p></c:rich></c:tx></c:title>");
    }
    sb_str(&b, "<c:plotArea><c:layout/>");
    if (e->chart_kind == 1) sb_str(&b, "<c:lineChart><c:grouping val=\"standard\"/>");
    else sb_str(&b, "<c:barChart><c:barDir val=\"col\"/><c:grouping val=\"clustered\"/>");
    sb_str(&b, "<c:ser><c:idx val=\"0\"/><c:order val=\"0\"/><c:tx><c:strRef><c:f>Sheet1!$B$1</c:f><c:strCache><c:ptCount val=\"1\"/><c:pt idx=\"0\"><c:v>Series1</c:v></c:pt></c:strCache></c:strRef></c:tx>");
    sb_str(&b, "<c:cat><c:strRef><c:f>"); sb_str(&b, cref); sb_str(&b, "</c:f><c:strCache><c:ptCount val=\"");
    sb_num(&b, n); sb_str(&b, "\"/>");
    for (int i = 0; i < n; i++) {
        sb_str(&b, "<c:pt idx=\""); sb_num(&b, i); sb_str(&b, "\"><c:v>");
        sb_esc(&b, e->cats[i] ? e->cats[i] : "");
        sb_str(&b, "</c:v></c:pt>");
    }
    sb_str(&b, "</c:strCache></c:strRef></c:cat>");
    sb_str(&b, "<c:val><c:numRef><c:f>"); sb_str(&b, vref); sb_str(&b, "</c:f><c:numCache><c:formatCode>General</c:formatCode><c:ptCount val=\"");
    sb_num(&b, n); sb_str(&b, "\"/>");
    for (int i = 0; i < n; i++) {
        sb_str(&b, "<c:pt idx=\""); sb_num(&b, i); sb_str(&b, "\"><c:v>");
        sb_num(&b, e->vals[i]);
        sb_str(&b, "</c:v></c:pt>");
    }
    sb_str(&b, "</c:numCache></c:numRef></c:val></c:ser>");
    sb_str(&b, "<c:axId val=\"111111111\"/><c:axId val=\"222222222\"/>");
    if (e->chart_kind == 1) sb_str(&b, "</c:lineChart>");
    else sb_str(&b, "</c:barChart>");
    sb_str(&b, "<c:catAx><c:axId val=\"111111111\"/><c:scaling><c:orientation val=\"minMax\"/></c:scaling><c:delete val=\"0\"/><c:axPos val=\"b\"/><c:crossAx val=\"222222222\"/></c:catAx>");
    sb_str(&b, "<c:valAx><c:axId val=\"222222222\"/><c:scaling><c:orientation val=\"minMax\"/></c:scaling><c:delete val=\"0\"/><c:axPos val=\"l\"/><c:crossAx val=\"111111111\"/></c:valAx>");
    sb_str(&b, "</c:plotArea>");
    sb_str(&b, "<c:legend><c:legendPos val=\"r\"/></c:legend><c:plotVisOnly val=\"1\"/><c:dispBlanksAs val=\"gap\"/>");
    sb_str(&b, "<c:externalData r:id=\"rId1\"><c:autoUpdate val=\"0\"/></c:externalData>");
    sb_str(&b, "</c:chart></c:chartSpace>");
    return sb_done(&b);
}
static char *chart_rels(int no) {
    SB b = {0};
    sb_str(&b, REL_PKG);
    sb_str(&b, "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/package\" Target=\"../embeddings/Microsoft_Excel_Worksheet");
    sb_num(&b, (long)no);
    sb_str(&b, ".xlsx\"/></Relationships>");
    return sb_done(&b);
}

/* ---------------- archive writer ---------------- */
static void zip_add(mz_zip_archive *zip, const char *name, char *data) {
    mz_zip_writer_add_mem(zip, name, data, strlen(data), MZ_DEFAULT_COMPRESSION);
}

/* Assign media part indices and relationship ids before serializing. */
static void assign_images(Presentation *deck) {
    for (Slide *s = deck->slides; s; s = s->next) {
        int rid = 2;   /* rId1 is the slide layout */
        for (Element *e = s->elements; e; e = e->next) {
            if (e->kind == 3) {
                e->img_no = ++deck->media;
                e->img_rid = rid++;
                if (e->img_is_svg && e->img_fb) {
                    e->img_fb_no = ++deck->media;
                    e->img_fb_rid = rid++;
                }
            }
            if (e->link) e->link_rid = rid++;
            if (e->kind == 5) {
                e->chart_no = ++deck->media;
                e->chart_rid = rid++;
            }
        }
        if (s->notes) s->notes_rid = rid++;
    }
}

int save_presentation(Presentation *deck, const char *path) {
    mz_zip_archive zip;
    char *tmp;
    memset(&zip, 0, sizeof zip);
    if (!mz_zip_writer_init_file(&zip, path, 0)) return 0;

    assign_images(deck);

    tmp = root_rels();       zip_add(&zip, "_rels/.rels", tmp); free(tmp);
    tmp = content_types(deck); zip_add(&zip, "[Content_Types].xml", tmp); free(tmp);

    tmp = presentation_xml(deck); zip_add(&zip, "ppt/presentation.xml", tmp); free(tmp);
    tmp = presentation_rels(deck); zip_add(&zip, "ppt/_rels/presentation.xml.rels", tmp); free(tmp);

    tmp = master_xml();      zip_add(&zip, "ppt/slideMasters/slideMaster1.xml", tmp); free(tmp);
    tmp = master_rels();     zip_add(&zip, "ppt/slideMasters/_rels/slideMaster1.xml.rels", tmp); free(tmp);

    tmp = layout_xml();      zip_add(&zip, "ppt/slideLayouts/slideLayout1.xml", tmp); free(tmp);
    tmp = layout_rels();     zip_add(&zip, "ppt/slideLayouts/_rels/slideLayout1.xml.rels", tmp); free(tmp);

    tmp = theme_xml();       zip_add(&zip, "ppt/theme/theme1.xml", tmp); free(tmp);

    for (Slide *s = deck->slides; s; s = s->next) {
        char p[128];
        for (Element *e = s->elements; e; e = e->next) {
            if (e->kind != 3) continue;
            snprintf(p, sizeof p, "ppt/media/image%d.%s", e->img_no, e->img_ext);
            if (!mz_zip_writer_add_file(&zip, p, e->img_path, NULL, 0, MZ_DEFAULT_COMPRESSION))
                { mz_zip_writer_end(&zip); return 0; }
            if (e->img_fb_no) {
                snprintf(p, sizeof p, "ppt/media/image%d.png", e->img_fb_no);
                if (!mz_zip_writer_add_file(&zip, p, e->img_fb, NULL, 0, MZ_DEFAULT_COMPRESSION))
                    { mz_zip_writer_end(&zip); return 0; }
            }
        }
        for (Element *e = s->elements; e; e = e->next) {
            if (e->kind != 5) continue;
            snprintf(p, sizeof p, "ppt/charts/chart%d.xml", e->chart_no);
            tmp = chart_part(e); zip_add(&zip, p, tmp); free(tmp);
            snprintf(p, sizeof p, "ppt/charts/_rels/chart%d.xml.rels", e->chart_no);
            tmp = chart_rels(e->chart_no); zip_add(&zip, p, tmp); free(tmp);
            size_t xlslen = 0;
            void *xls = write_xlsx_mem(e, &xlslen);
            if (xls) {
                snprintf(p, sizeof p, "ppt/embeddings/Microsoft_Excel_Worksheet%d.xlsx", e->chart_no);
                mz_zip_writer_add_mem(&zip, p, xls, xlslen, MZ_DEFAULT_COMPRESSION);
                free(xls);
            }
        }
        snprintf(p, sizeof p, "ppt/slides/slide%d.xml", s->id);
        tmp = slide_xml(s); zip_add(&zip, p, tmp); free(tmp);
        snprintf(p, sizeof p, "ppt/slides/_rels/slide%d.xml.rels", s->id);
        tmp = slide_rels(s); zip_add(&zip, p, tmp); free(tmp);
        if (s->notes_rid) {
            snprintf(p, sizeof p, "ppt/notesSlides/notesSlide%d.xml", s->id);
            tmp = notes_xml(s); zip_add(&zip, p, tmp); free(tmp);
            snprintf(p, sizeof p, "ppt/notesSlides/_rels/notesSlide%d.xml.rels", s->id);
            tmp = notes_rels(s->id); zip_add(&zip, p, tmp); free(tmp);
        }
    }

    if (!mz_zip_writer_finalize_archive(&zip)) { mz_zip_writer_end(&zip); return 0; }
    if (!mz_zip_writer_end(&zip)) return 0;
    return 1;
}

void free_presentation(Presentation *deck) {
    if (!deck) return;
    Slide *s = deck->slides;
    while (s) {
        Slide *ns = s->next;
        Element *e = s->elements;
        while (e) {
            Element *ne = e->next;
            for (int i = 0; i < e->nparas; i++) free(e->paras[i].text);
            free(e->paras);
            free(e->img_path);
            free(e->img_fb);
            free(e->font);
            free(e->link);
            free(e->bu_char);
            if (e->kind == 4) {
                for (int r = 0; r < e->rows; r++) {
                    for (int c = 0; c < e->cols; c++) free(e->cell[r][c]);
                    free(e->cell[r]);
                }
                free(e->cell);
            }
            if (e->kind == 5) {
                for (int i = 0; i < e->ncats; i++) free(e->cats[i]);
                free(e->cats);
                free(e->vals);
                free(e->ctitle);
            }
            free(e);
            e = ne;
        }
        free(s->notes);
        free(s);
        s = ns;
    }
    free(deck);
}


#define MAXTOK 16
#define TOKLEN 512

typedef struct {
    int indent;
    char tok[MAXTOK][TOKLEN];
    int nt;
    long line;      /* 1-based for diagnostics */
} Line;

static const char *g_file = "<stdin>";
static int g_err = 0;

static void diag(long line, const char *msg) {
    fprintf(stderr, "present: %s:%ld: %s\n", g_file, line, msg);
    g_err++;
}

/* Return index of first non-space char (for indent). */
static int indent_of(const char *s) {
    int k = 0;
    while (s[k] == ' ' || s[k] == '\t') k += (s[k] == '\t') ? 4 : 1;
    return k;
}

static void tokenize(const char *s, Line *ln) {
    int i = indent_of(s), k = 0;
    while (s[i] && k < MAXTOK) {
        while (s[i] == ' ' || s[i] == '\t') i++;
        if (!s[i]) break;
        int quoted = 0, j = 0;
        if (s[i] == '"') { quoted = 1; i++; }
        while (s[i] && (quoted ? s[i] != '"' : (s[i] != ' ' && s[i] != '\t')) && j < TOKLEN - 1) {
            if (quoted && s[i] == '\\' && s[i + 1]) {
                char e = s[i + 1];
                if (e == 'n') ln->tok[k][j++] = '\n';
                else if (e == 't') ln->tok[k][j++] = '\t';
                else if (e == '\\') ln->tok[k][j++] = '\\';
                else if (e == '"') ln->tok[k][j++] = '"';
                else { ln->tok[k][j++] = '\\'; ln->tok[k][j++] = e; }
                i += 2;
            } else {
                ln->tok[k][j++] = s[i++];
            }
        }
        if (quoted && s[i] == '"') i++;
        if (!quoted && j && ln->tok[k][j - 1] == ':') j--;  /* strip trailing ':' */
        ln->tok[k][j] = 0;
        k++;
    }
    ln->nt = k;
}


static int shape_kind(const char *s) {
    if (!strcmp(s, "rect")) return SHAPE_RECT;
    if (!strcmp(s, "roundrect") || !strcmp(s, "round_rect")) return SHAPE_ROUND_RECT;
    if (!strcmp(s, "ellipse") || !strcmp(s, "oval")) return SHAPE_ELLIPSE;
    if (!strcmp(s, "triangle")) return SHAPE_TRIANGLE;
    if (!strcmp(s, "diamond")) return SHAPE_DIAMOND;
    if (!strcmp(s, "hexagon")) return SHAPE_HEXAGON;
    if (!strcmp(s, "star") || !strcmp(s, "star5")) return SHAPE_STAR5;
    if (!strcmp(s, "heart")) return SHAPE_HEART;
    return 0;
}

/* ---------------- compiler state ---------------- */
static Presentation *g_deck;
static Slide *g_cur;
static Element *g_el;
static int g_mode;   /* 0 normal, 1 bullets, 2 numbers */

static Line *g_lines;
static int g_n, g_cap;

/* element names for relative placement (below / right_of) */
typedef struct { Slide *slide; char *name; Element *el; int used; } Ref;
static Ref *g_refs;
static int g_nrefs, g_crefs;

static char *lstrdup(const char *s) {
    size_t n = strlen(s);
    char *p = malloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}
static void ref_add(Slide *sl, const char *name, Element *e) {
    if (g_nrefs >= g_crefs) {
        int nc = g_crefs ? g_crefs * 2 : 16;
        g_refs = realloc(g_refs, (size_t)nc * sizeof(Ref));
        g_crefs = nc;
    }
    g_refs[g_nrefs].slide = sl;
    g_refs[g_nrefs].name = lstrdup(name);
    g_refs[g_nrefs].el = e;
    g_refs[g_nrefs].used = 0;
    g_nrefs++;
}
static Element *ref_find(const char *name) {
    for (int i = 0; i < g_nrefs; i++)
        if (g_refs[i].slide == g_cur && !strcmp(g_refs[i].name, name)) {
            g_refs[i].used = 1;
            return g_refs[i].el;
        }
    return NULL;
}

/* variables + macros + repeat iteration counter */
#define MAXVARS 64
typedef struct { char name[512]; char val[2048]; } Var;
static Var g_vars[MAXVARS];
static int g_nvars;
typedef struct { char name[512]; int start; int end; } Macro;
static Macro g_macros[64];
static int g_nmacros;
static int g_n_iter = 0;   /* current repeat iteration, 1-based */
static char g_def_font[512];
static int g_def_font_set = 0;
static unsigned g_def_color = 0x000000;
static int g_warn_unused = 0;

static int is_int(const char *s) {
    if (!*s) return 0;
    if (*s == '-') s++;
    if (!*s) return 0;
    for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}
static const char *var_get(const char *name) {
    for (int i = 0; i < g_nvars; i++)
        if (!strcmp(g_vars[i].name, name)) return g_vars[i].val;
    return NULL;
}
static void var_set(const char *name, const char *val) {
    for (int i = 0; i < g_nvars; i++)
        if (!strcmp(g_vars[i].name, name)) { snprintf(g_vars[i].val, sizeof g_vars[i].val, "%s", val); return; }
    if (g_nvars < MAXVARS) {
        snprintf(g_vars[g_nvars].name, sizeof g_vars[g_nvars].name, "%s", name);
        snprintf(g_vars[g_nvars].val, sizeof g_vars[g_nvars].val, "%s", val);
        g_nvars++;
    }
}
static void subst(char *out, size_t n, const char *in) {
    size_t o = 0;
    while (*in && o + 1 < n) {
        if (in[0] == '$' && in[1] == 'n') {
            char b[16];
            int l = snprintf(b, sizeof b, "%d", g_n_iter);
            for (int i = 0; i < l && o + 1 < n; i++) out[o++] = b[i];
            in += 2;
        } else if (in[0] == '{') {
            const char *e = strchr(in, '}');
            if (e) {
                size_t len = (size_t)(e - in - 1);
                const char *rep = NULL;
                for (int i = 0; i < g_nvars; i++)
                    if (strlen(g_vars[i].name) == len && !strncmp(g_vars[i].name, in + 1, len))
                        { rep = g_vars[i].val; break; }
                if (rep) while (*rep && o + 1 < n) out[o++] = *rep++;
                else for (size_t k = 0; k <= len && o + 1 < n; k++) out[o++] = in[k];
                in = e + 1;
            } else out[o++] = *in++;
        } else out[o++] = *in++;
    }
    out[o] = 0;
}
static const char *S(const char *s) {
    static char bufs[8][2048];
    static int idx = 0;
    char *out = bufs[idx % 8];
    idx++;
    subst(out, sizeof bufs[0], s);
    return out;
}

static void new_slide(void) {
    g_cur = add_slide(g_deck);
    g_el = NULL;
    g_mode = 0;
}

static void make_element(const char *kw, char tok[][TOKLEN], int nt, long line) {
    Element *e = NULL;
    if (!strcmp(kw, "title")) {
        e = put_title(g_cur, nt > 1 ? S(tok[1]) : "");
        g_mode = 0;
    } else if (!strcmp(kw, "text")) {
        e = put_textbox(g_cur, nt > 1 ? S(tok[1]) : "");
        g_mode = 0;
    } else if (!strcmp(kw, "bullets")) {
        e = put_textbox(g_cur, NULL);
        g_mode = 1;
    } else if (!strcmp(kw, "numbers")) {
        e = put_textbox(g_cur, NULL);
        g_mode = 2;
    } else if (!strcmp(kw, "shape")) {
        int k = nt > 1 ? shape_kind(tok[1]) : 0;
        if (!k) { diag(line, "unknown shape kind"); return; }
        e = put_shape(g_cur, k, NULL);
        g_mode = 0;
    } else if (!strcmp(kw, "image")) {
        if (nt < 2) { diag(line, "image needs a file path"); return; }
        const char *fb = NULL;
        if (nt >= 4 && !strcmp(tok[2], "fallback")) fb = tok[3];
        e = put_image(g_cur, tok[1], fb);
        g_mode = 0;
    } else if (!strcmp(kw, "table")) {
        int r = nt > 1 ? atoi(tok[1]) : 1;
        int c = nt > 2 ? atoi(tok[2]) : 1;
        e = put_table(g_cur, r, c);
        g_mode = 0;
    } else if (!strcmp(kw, "chart")) {
        int k = (nt > 1 && !strcmp(tok[1], "line")) ? 1 : 0;
        e = put_chart(g_cur, k);
        g_mode = 0;
    } else {
        diag(line, "unknown statement");
        return;
    }
    g_el = e;
    if (e && e->kind <= 1) {
        e->font_size(e, 18);
        e->color(e, g_def_color);
        if (g_def_font_set) { free(e->font); e->font = lstrdup(g_def_font); }
    }
    for (int t = 0; t < nt - 1; t++)
        if (e && !strcmp(tok[t], "as")) ref_add(g_cur, tok[t + 1], e);
}

static void apply_prop(const Line *ln) {
    if (!g_el) { diag(ln->line, "property without an element"); return; }
    const char *kw = ln->tok[0];
    Element *e = g_el;
    if (!strcmp(kw, "at") && ln->nt >= 3) e->at(e, atol(ln->tok[1]), atol(ln->tok[2]));
    else if (!strcmp(kw, "size") && ln->nt >= 3) e->size(e, atol(ln->tok[1]), atol(ln->tok[2]));
    else if (!strcmp(kw, "font_size") && ln->nt >= 2) e->font_size(e, atoi(ln->tok[1]));
    else if (!strcmp(kw, "bold")) e->bold(e, 1);
    else if (!strcmp(kw, "line_spacing") && ln->nt >= 2) e->lspc = atoi(ln->tok[1]);
    else if (!strcmp(kw, "color") && ln->nt >= 2) e->color(e, parse_hex(S(ln->tok[1])));
    else if (!strcmp(kw, "fill") && ln->nt >= 2) e->fill(e, parse_hex(S(ln->tok[1])));
    else if (!strcmp(kw, "line_color") && ln->nt >= 2) e->line_color(e, parse_hex(S(ln->tok[1])));
    else if (!strcmp(kw, "line_width") && ln->nt >= 2) e->line_width(e, atoi(ln->tok[1]));
    else if (!strcmp(kw, "fill_alpha") && ln->nt >= 2) e->fill_a = atoi(ln->tok[1]);
    else if (!strcmp(kw, "line_alpha") && ln->nt >= 2) e->line_a = atoi(ln->tok[1]);
    else if (!strcmp(kw, "fill_gradient") && ln->nt >= 3) {
        e->grad1 = parse_hex(S(ln->tok[1]));
        e->grad2 = parse_hex(S(ln->tok[2]));
        e->has_grad = 1;
    }
    else if (!strcmp(kw, "cell") && ln->nt >= 4 && e->kind == 4)
        table_set(e, atoi(ln->tok[1]), atoi(ln->tok[2]), S(ln->tok[3]));
    else if (!strcmp(kw, "chart_title") && ln->nt >= 2 && e->kind == 5)
        chart_title(e, S(ln->tok[1]));
    else if (!strcmp(kw, "cat") && ln->nt >= 2 && e->kind == 5)
        chart_add_cat(e, S(ln->tok[1]));
    else if (!strcmp(kw, "value") && ln->nt >= 2 && e->kind == 5)
        chart_add_val(e, atol(ln->tok[1]));
    else if (!strcmp(kw, "grayscale") && e->kind == 3)
        e->grayscl = 1;
    else if (!strcmp(kw, "item") && ln->nt >= 2) {
        if (g_mode == 1) e->bullet(e, S(ln->tok[1]));
        else if (g_mode == 2) e->number(e, S(ln->tok[1]));
        else e->para(e, S(ln->tok[1]));
    } else if (!strcmp(kw, "para") && ln->nt >= 2) {
        e->para(e, S(ln->tok[1]));
    } else if (!strcmp(kw, "link") && ln->nt >= 2) {
        free(e->link); e->link = lstrdup(S(ln->tok[1]));
    } else if (!strcmp(kw, "font") && ln->nt >= 2) {
        free(e->font); e->font = lstrdup(S(ln->tok[1]));
    } else if (!strcmp(kw, "rotate") && ln->nt >= 2) {
        e->rot = atoi(ln->tok[1]);
    } else if (!strcmp(kw, "bullet_char") && ln->nt >= 2) {
        free(e->bu_char); e->bu_char = lstrdup(ln->tok[1]);
    } else if (!strcmp(kw, "bullet_color") && ln->nt >= 2) {
        e->bu_clr = parse_hex(ln->tok[1]); e->has_bu_clr = 1;
    } else if (!strcmp(kw, "level") && ln->nt >= 2) {
        e->bu_lvl = atoi(ln->tok[1]);
    } else if (!strcmp(kw, "top") && ln->nt >= 2) {
        e->y = atol(ln->tok[1]);
    } else if (!strcmp(kw, "left") && ln->nt >= 2) {
        e->x = atol(ln->tok[1]);
    } else if (!strcmp(kw, "center_x")) {
        e->x = (g_deck->sw / PX - e->w) / 2;
    } else if (!strcmp(kw, "center_y")) {
        e->y = (g_deck->sh / PX - e->h) / 2;
    } else if (!strcmp(kw, "right")) {
        e->x = g_deck->sw / PX - e->w;
    } else if (!strcmp(kw, "bottom")) {
        e->y = g_deck->sh / PX - e->h;
    } else if (!strcmp(kw, "below") && ln->nt >= 3) {
        Element *t = ref_find(ln->tok[1]);
        if (t) e->below(e, t, atol(ln->tok[2]));
        else diag(ln->line, "unknown name in 'below'");
    } else if (!strcmp(kw, "right_of") && ln->nt >= 3) {
        Element *t = ref_find(ln->tok[1]);
        if (t) e->right_of(e, t, atol(ln->tok[2]));
        else diag(ln->line, "unknown name in 'right_of'");
    } else if (!strcmp(kw, "fallback") && ln->nt >= 2 && e->kind == 3) {
        /* image fallback supplied as a property; not used for non-image */
        (void)0;
    } else {
        diag(ln->line, "unknown property");
    }
}

static int is_stmt_kw(const char *kw) {
    return !strcmp(kw, "slide") || !strcmp(kw, "presentation") ||
           !strcmp(kw, "background") || !strcmp(kw, "duration") ||
           !strcmp(kw, "transition") || !strcmp(kw, "deck") ||
           !strcmp(kw, "let") || !strcmp(kw, "footer") ||
           !strcmp(kw, "if") || !strcmp(kw, "else") ||
           !strcmp(kw, "macro") || !strcmp(kw, "call") ||
           !strcmp(kw, "title") || !strcmp(kw, "text") ||
           !strcmp(kw, "bullets") || !strcmp(kw, "numbers") ||
           !strcmp(kw, "shape") || !strcmp(kw, "image") ||
           !strcmp(kw, "table") || !strcmp(kw, "chart") ||
           !strcmp(kw, "notes") ||
           !strcmp(kw, "repeat");
}
static int find_body_end(int start, int indent) {
    int k = start;
    while (k < g_n && g_lines[k].indent > indent) k++;
    return k;
}
static int eval_cond(Line *ln) {
    if (ln->nt < 4) return -1;
    const char *lhs = ln->tok[1], *op = ln->tok[2], *rhs = ln->tok[3];
    char lbuf[64];
    if (!strcmp(lhs, "$n")) snprintf(lbuf, sizeof lbuf, "%d", g_n_iter);
    else { const char *v = var_get(lhs); if (!v) return -1; snprintf(lbuf, sizeof lbuf, "%s", v); }
    if (is_int(lbuf) && is_int(rhs)) {
        long A = atol(lbuf), B = atol(rhs);
        if (!strcmp(op, "==")) return A == B;
        if (!strcmp(op, "!=")) return A != B;
        if (!strcmp(op, ">")) return A > B;
        if (!strcmp(op, "<")) return A < B;
        if (!strcmp(op, ">=")) return A >= B;
        if (!strcmp(op, "<=")) return A <= B;
        return -1;
    }
    if (!strcmp(op, "==")) return !strcmp(lbuf, rhs);
    if (!strcmp(op, "!=")) return strcmp(lbuf, rhs) != 0;
    return -1;
}

static void execute_range(int a, int b) {
    int idx = a;
    while (idx < b) {
        Line *ln = &g_lines[idx];
        const char *kw = ln->tok[0];

        if (!strcmp(kw, "repeat")) {
            int count = ln->nt >= 2 ? atoi(ln->tok[1]) : 1;
            if (count < 0) count = 0;
            if (count > 500) count = 500;
            int end = find_body_end(idx + 1, ln->indent);
            for (int r = 0; r < count; r++) { g_n_iter = r + 1; execute_range(idx + 1, end); }
            g_n_iter = 0;
            idx = end;
            continue;
        }
        if (!strcmp(kw, "if")) {
            int cond = eval_cond(ln);
            if (cond < 0) diag(ln->line, "bad if condition");
            int end = find_body_end(idx + 1, ln->indent);
            if (cond) execute_range(idx + 1, end);
            idx = end;
            if (idx < g_n && g_lines[idx].indent == ln->indent && !strcmp(g_lines[idx].tok[0], "else")) {
                int eend = find_body_end(idx + 1, g_lines[idx].indent);
                if (!cond) execute_range(idx + 1, eend);
                idx = eend;
            }
            continue;
        }
        if (!strcmp(kw, "macro")) {
            if (ln->nt >= 2 && g_nmacros < 64) {
                Macro *m = &g_macros[g_nmacros++];
                snprintf(m->name, sizeof m->name, "%s", ln->tok[1]);
                m->start = idx + 1;
                m->end = find_body_end(idx + 1, ln->indent);
            }
            idx = find_body_end(idx + 1, ln->indent);
            continue;
        }
        if (!strcmp(kw, "call")) {
            int found = 0;
            for (int i = 0; i < g_nmacros; i++)
                if (!strcmp(g_macros[i].name, ln->tok[1])) { execute_range(g_macros[i].start, g_macros[i].end); found = 1; break; }
            if (!found) diag(ln->line, "unknown macro");
            idx++;
            continue;
        }

        if (is_stmt_kw(kw)) {
            if (!strcmp(kw, "slide")) new_slide();
            else if (!strcmp(kw, "presentation")) { /* optional deck label */
            } else if (!strcmp(kw, "background") && ln->nt >= 2) {
                if (g_cur) { g_cur->bg = parse_hex(ln->tok[1]); g_cur->has_bg = 1; }
                else diag(ln->line, "background before any slide");
            } else if (!strcmp(kw, "duration") && ln->nt >= 2) {
                if (g_cur) { g_cur->dur_ms = atoi(ln->tok[1]) * 1000; g_cur->has_dur = 1; }
                else diag(ln->line, "duration before any slide");
            } else if (!strcmp(kw, "transition") && ln->nt >= 2) {
                if (g_cur) {
                    if (!strcmp(ln->tok[1], "fade")) g_cur->trans = 1;
                    else if (!strcmp(ln->tok[1], "wipe")) g_cur->trans = 2;
                    else diag(ln->line, "unknown transition (fade|wipe)");
                } else diag(ln->line, "transition before any slide");
            } else if (!strcmp(kw, "deck") && ln->nt >= 2) {
                if (!strcmp(ln->tok[1], "font") && ln->nt >= 3) {
                    snprintf(g_def_font, sizeof g_def_font, "%s", S(ln->tok[2]));
                    g_def_font_set = 1;
                } else if (!strcmp(ln->tok[1], "color") && ln->nt >= 3) {
                    g_def_color = parse_hex(S(ln->tok[2]));
                } else if (!strcmp(ln->tok[1], "widescreen") || !strcmp(ln->tok[1], "16x9")) {
                    g_deck->sw = 12192000L; g_deck->sh = 6858000L;
                } else { g_deck->sw = 9144000L; g_deck->sh = 6858000L; }
            } else if (!strcmp(kw, "let") && ln->nt >= 4) {
                var_set(ln->tok[1], ln->tok[3]);
            } else if (!strcmp(kw, "notes") && ln->nt >= 2) {
                if (g_cur) { free(g_cur->notes); g_cur->notes = lstrdup(S(ln->tok[1])); }
                else diag(ln->line, "notes before any slide");
            } else if (!strcmp(kw, "footer") && ln->nt >= 2) {
                if (!g_cur) diag(ln->line, "footer before any slide");
                else {
                    long w = g_deck->sw / PX, h = g_deck->sh / PX;
                    Element *fe = put_textbox(g_cur, S(ln->tok[1]));
                    fe->at(fe, 0, h - 50)->size(fe, w, 40);
                    fe->font_size(fe, 14)->color(fe, 0x808080);
                }
            } else {
                if (!g_cur) { diag(ln->line, "element before any slide"); }
                else make_element(kw, ln->tok, ln->nt, ln->line);
            }
        } else {
            apply_prop(ln);
        }
        idx++;
    }
}

static int load_file(const char *path, int depth) {
    if (depth > 8) { g_err++; fprintf(stderr, "present: include depth exceeded at %s\n", path); return -1; }
    FILE *f = fopen(path, "r");
    if (!f) { g_err++; fprintf(stderr, "present: cannot open include '%s'\n", path); return -1; }
    char buf[512];
    while (fgets(buf, sizeof buf, f)) {
        size_t len = strlen(buf);
        while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = 0;
        int ind = indent_of(buf);
        const char *body = buf + ind;
        while (*body == ' ' || *body == '\t') body++;
        if (*body == '#' || !*body) continue;
        if (g_n >= g_cap) {
            g_cap = g_cap ? g_cap * 2 : 64;
            g_lines = realloc(g_lines, (size_t)g_cap * sizeof(Line));
        }
        Line *ln = &g_lines[g_n];
        memset(ln, 0, sizeof *ln);
        ln->line = g_n + 1;
        ln->indent = ind;
        tokenize(body, ln);
        if (ln->nt >= 2 && !strcmp(ln->tok[0], "include")) {
            load_file(S(ln->tok[1]), depth + 1);
            continue;
        }
        g_n++;
    }
    fclose(f);
    return 0;
}

static int compile(const char *path) {
    g_lines = NULL; g_n = 0; g_cap = 0;
    load_file(path, 0);

    g_deck = create_presentation();
    execute_range(0, g_n);

    for (Slide *s = g_deck->slides; s; s = s->next) {
        int cnt = 0;
        for (Element *e = s->elements; e; e = e->next) cnt++;
        if (!cnt) fprintf(stderr, "present: warning: slide %d has no elements\n", s->id);
    }
    if (g_warn_unused)
        for (int i = 0; i < g_nrefs; i++)
            if (!g_refs[i].used) fprintf(stderr, "present: warning: name '%s' never used\n", g_refs[i].name);

    free(g_lines); g_lines = NULL; g_n = 0; g_cap = 0;
    for (int i = 0; i < g_nrefs; i++) free(g_refs[i].name);
    free(g_refs); g_refs = NULL; g_nrefs = g_crefs = 0;
    return g_err == 0;
}

static const char *kind_name(int k) {
    switch (k) {
        case 0: return "title";
        case 1: return "text";
        case 2: return "shape";
        case 3: return "image";
        case 4: return "table";
        case 5: return "chart";
        default: return "?";
    }
}
static void dump_elem(Element *e) {
    printf("    #%d %s @(%ld,%ld)+%ldx%ld", e->id, kind_name(e->kind),
           e->x, e->y, e->w, e->h);
    if (e->rot) printf(" rot=%d", e->rot);
    if (e->bld || e->fsz != 18 || e->rgb || (e->font && *e->font)) {
        printf(" font=%d%s color=%06X", e->fsz, e->bld ? " bold" : "", e->rgb);
        if (e->font && *e->font) printf(" typeface=\"%s\"", e->font);
    }
    if (e->kind == 2) {
        if (e->has_fill) printf(" fill=%06X", e->fillc);
        if (e->has_grad) printf(" grad=%06X-%06X", e->grad1, e->grad2);
        if (e->fill_a > 0) printf(" fill_alpha=%d", e->fill_a);
        if (e->has_line) printf(" line=%06X w=%d", e->line, e->line_w);
        if (e->line_a > 0) printf(" line_alpha=%d", e->line_a);
    } else if (e->kind == 3) {
        printf(" src=\"%s\"", e->img_path ? e->img_path : "");
        if (e->img_fb) printf(" fb=\"%s\"", e->img_fb);
        if (e->grayscl) printf(" grayscale");
        if (e->link) printf(" link=\"%s\"", e->link);
    } else if (e->kind == 4) {
        printf(" rows=%d cols=%d", e->rows, e->cols);
    } else if (e->kind == 5) {
        printf(" chart=%s cats=%d vals=%d title=\"%s\"",
               e->chart_kind ? "line" : "column", e->ncats, e->nvals,
               e->ctitle ? e->ctitle : "");
    }
    if (e->link && e->kind != 3) printf(" link=\"%s\"", e->link);
    int hasbullet = 0;
    for (int i = 0; i < e->nparas; i++) if (e->paras[i].bullet) hasbullet = 1;
    if (hasbullet) {
        printf(" bulleted(%d) lvl=%d", e->nparas, e->bu_lvl);
        if (e->bu_char && *e->bu_char) printf(" glyph=\"%s\"", e->bu_char);
        if (e->has_bu_clr) printf(" color=%06X", e->bu_clr);
    }
    printf("\n");
    for (int i = 0; i < e->nparas && i < 8; i++)
        printf("        p%d: \"%.40s\"\n", i, e->paras[i].text);
}
static void dump_deck(Presentation *deck) {
    printf("deck slides=%d size=%ldx%ld EMU (%ldx%ld px)\n", deck->slide_count,
           deck->sw, deck->sh, deck->sw / PX, deck->sh / PX);
    int sn = 0;
    for (Slide *s = deck->slides; s; s = s->next) {
        sn++;
        printf("slide %d (sldId %d):", sn, s->sldId);
        if (s->has_bg) printf(" bg=%06X", s->bg);
        if (s->has_dur) printf(" duration=%dms", s->dur_ms);
        if (s->trans == 1) printf(" transition=fade");
        else if (s->trans == 2) printf(" transition=wipe");
        if (s->notes) printf(" notes=\"%.50s\"", s->notes);
        printf("\n");
        for (Element *e = s->elements; e; e = e->next) dump_elem(e);
    }
}

static void usage(void) {
    printf("usage: present <input.pres> [output.pptx] [options]\n");
    printf("       present -h | --help\n");
    printf("Compile a Slidescript .pres source into a valid .pptx.\n");
    printf("  --preview      also export a PDF preview via LibreOffice\n");
    printf("  --diagnose     print a layout report (positions/sizes) without writing\n");
    printf("  --warn-unused  warn about element names never used by below/right_of\n");
}

int main(int argc, char **argv) {
    const char *in = NULL;
    const char *out = "output.pptx";
    int preview = 0, diagnose = 0, have_in = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage();
            return 0;
        } else if (!strcmp(argv[i], "--preview")) {
            preview = 1;
        } else if (!strcmp(argv[i], "--diagnose")) {
            diagnose = 1;
        } else if (!strcmp(argv[i], "--warn-unused")) {
            g_warn_unused = 1;
        } else if (!have_in) {
            in = argv[i];
            have_in = 1;
        } else {
            out = argv[i];
        }
    }
    if (!have_in) {
        fprintf(stderr, "present: no input file specified\n");
        usage();
        return 1;
    }
    g_file = in;
    int ok = compile(in);
    if (!ok) { free_presentation(g_deck); return 1; }
    if (diagnose) { dump_deck(g_deck); free_presentation(g_deck); return 0; }
    if (!save_presentation(g_deck, out)) {
        fprintf(stderr, "present: failed to write %s\n", out);
        free_presentation(g_deck);
        return 1;
    }
    free_presentation(g_deck);
    printf("present: wrote %s\n", out);
    if (preview) {
        char cmd[512];
        const char *base = strrchr(out, '/');
        base = base ? base + 1 : out;
        snprintf(cmd, sizeof cmd, "soffice --headless --convert-to pdf --outdir /tmp %s 2>/dev/null", out);
        if (system(cmd) == 0) printf("present: preview pdf at /tmp/%s.pdf\n", base);
    }
    return 0;
}
