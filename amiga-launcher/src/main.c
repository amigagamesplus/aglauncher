#include <exec/types.h>
#include <exec/memory.h>
#include <intuition/intuition.h>
#include <graphics/gfxbase.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <stdio.h>
#include <string.h>

#include "catalog.h"
#include "font_cond.h"

#define ROWS  24
#define GLYPH_BYTES 16
#define FONT_BYTES  (97 * GLYPH_BYTES)

#define KEY_ESC   0x45
#define KEY_UP    0x4C
#define KEY_DOWN  0x4D
#define KEY_RIGHT 0x4E
#define KEY_LEFT  0x4F
#define KEY_F1    0x50
#define KEY_F2    0x51

#define JOY_UP    0x01
#define JOY_DOWN  0x02
#define JOY_LEFT  0x04
#define JOY_RIGHT 0x08
#define JOY1DAT   (*(volatile UWORD *)0xDFF00C)

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
static UWORD *font_chip;   /* la fuente debe estar en Chip RAM para el blitter */
static Catalog catalog;

static UWORD pal[32] = {
    0x001, 0x024, 0x147, 0x3ac, 0xcde, 0xfff, 0xfd8, 0x000
};

static void rounded_rect(struct RastPort *rp, int x1, int y1, int x2, int y2)
{
    RectFill(rp, x1 + 1, y1, x2 - 1, y2);
    RectFill(rp, x1, y1 + 1, x2, y2 - 1);
}

static void panel(struct RastPort *rp, int x, int y, int w, int h)
{
    SetAPen(rp, 3); RectFill(rp, x,     y,     x + w - 1, y + h - 1);
    SetAPen(rp, 2); RectFill(rp, x + 1, y + 1, x + w - 2, y + h - 2);
    SetAPen(rp, 1); RectFill(rp, x + 2, y + 2, x + w - 3, y + h - 3);
}

static void bayer_dot(struct RastPort *rp, int px, int py,
                      int u, int v, int d, int t1, int t2, int t3)
{
    if ((d < t1 && ((u ^ v) & 1) == 0) ||
        (d >= t1 && d < t2 && (u & 1) == 0 && (v & 1) == 0) ||
        (d >= t2 && d < t3 && (u & 1) == 0 && (v & 1) == 0 && ((u ^ v) & 2) == 0)) {
        WritePixel(rp, px, py);
    }
}

/* dithering curvo Bayer 3 niveles en esquina 16x16 */
static void dither_corner(struct RastPort *rp, int x, int y, int sx, int sy)
{
    int u, v;
    SetAPen(rp, 2);
    for (v = 0; v < 16; v++) {
        for (u = 0; u < 16; u++) {
            bayer_dot(rp, x + u * sx, y + v * sy,
                      u, v, (u + 2) * (v + 2), 14, 26, 38);
        }
    }
}

/* dithering curvo suave en los extremos de la barra inferior (h = 8 px) */
static void dither_edge(struct RastPort *rp, int x, int y, int sx)
{
    int u, v;
    SetAPen(rp, 2);
    for (v = 0; v < 8; v++) {
        int curve = (v < 4) ? v : (7 - v);
        for (u = 0; u < 20; u++) {
            bayer_dot(rp, x + u * sx, y + v, u, v, u + curve, 7, 14, 20);
        }
    }
}

static int next_glyph(const char *s, int *pos)
{
    int c = (UBYTE)s[*pos];
    (*pos)++;
    if (c == 0xC3 && s[*pos] != 0) {
        int c2 = (UBYTE)s[*pos];
        if (c2 == 0xB1) { (*pos)++; return 95; } /* ñ (UTF-8) */
        if (c2 == 0x91) { (*pos)++; return 96; } /* Ñ (UTF-8) */
    }
    if (c == 0xF1) return 95; /* ñ (ISO-8859-1) */
    if (c == 0xD1) return 96; /* Ñ (ISO-8859-1) */
    if (c < 32 || c > 126) c = '?';
    return c - 32;
}

/* ancho en pixeles de una cadena con la fuente proporcional */
static int txt_width(const char *s)
{
    int i = 0, w = 0;
    while (s[i] != 0) w += font_cond_w[next_glyph(s, &i)] + 1;
    return w > 0 ? w - 1 : 0;
}

/* texto con la fuente condensada proporcional; y = fila superior; maxw = ancho maximo en px */
static void txt(struct RastPort *rp, int x, int y, int pen, const char *s, int maxw)
{
    int i = 0, g, w, cx = 0;
    SetAPen(rp, pen);
    while (s[i] != 0) {
        g = next_glyph(s, &i);
        w = font_cond_w[g];
        if (cx + w > maxw) break;
        BltTemplate((PLANEPTR)((UBYTE *)font_chip + g * GLYPH_BYTES),
                    0, 2, rp, x + cx, y, w, 8);
        cx += w + 1;
    }
}

static void draw_row(struct RastPort *rp, int top, int idx, int sel)
{
    char buf[112];
    int y = 17 + (idx - top) * 9;

    SetAPen(rp, 1);
    RectFill(rp, 7, y, 144, y + 8);
    if (idx < 0 || idx >= catalog.count) return;
    sprintf(buf, "%04d %s", idx + 1, catalog.games[idx].title);
    if (idx == sel) {
        int tw = txt_width(buf);
        int x2 = (tw > 134) ? 144 : (10 + tw);
        SetAPen(rp, 5);
        rounded_rect(rp, 7, y, x2, y + 8);
        txt(rp, 9, y + 1, 7, buf, 134);
    } else {
        txt(rp, 9, y + 1, 4, buf, 134);
    }
}

static void draw_scrollbar(struct RastPort *rp, int top)
{
    int ty;
    SetAPen(rp, 2);
    rounded_rect(rp, 146, 17, 149, 232);
    SetAPen(rp, 3);
    if (catalog.count <= ROWS) {
        RectFill(rp, 146, 17, 149, 232);
        return;
    }
    ty = 17 + (int)(((long)top * (216 - 10)) / (catalog.count - ROWS));
    rounded_rect(rp, 146, ty, 149, ty + 9);
}

static void draw_list(struct RastPort *rp, int top, int sel)
{
    int i;
    for (i = 0; i < ROWS; i++) draw_row(rp, top, top + i, sel);
}

enum {
    STR_SEARCH_TITLE = 0,
    STR_NOT_FOUND,
    STR_NO_COVER,
    STR_PUBLISHER,
    STR_DEVELOPER,
    STR_YEAR,
    STR_PLAYER,
    STR_PLAYERS,
    STR_LANGUAGE,
    STR_WHDLOAD,
    STR_PACKAGES,
    STR_COUNT
};

static const char * const ui_str[2][STR_COUNT] = {
    { "BUSCAR TITULO:", "No encontrado", "SIN CARATULA",
      "Editora", "Desarrollo", "Año", "jugador", "jugadores",
      "Idioma", "WHDLoad", "paquetes" },
    { "SEARCH TITLE:", "Not found", "NO COVER",
      "Publisher", "Developer", "Year", "player", "players",
      "Language", "WHDLoad", "packages" }
};

static const char *language_name(const char *code, int lang)
{
    static const struct {
        const char *code;
        const char *spanish;
        const char *english;
    } names[] = {
        { "en", "Ingles", "English" },
        { "de", "Aleman", "German" },
        { "fr", "Frances", "French" },
        { "es", "Espanol", "Spanish" },
        { "it", "Italiano", "Italian" },
        { "nl", "Neerlandes", "Dutch" },
        { "pl", "Polaco", "Polish" }
    };
    size_t i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(code, names[i].code) == 0) {
            return lang == 0 ? names[i].spanish : names[i].english;
        }
    }
    return code;
}

static void format_languages(const char *codes, int lang, char *output, size_t capacity)
{
    char token[CATALOG_LANGUAGES_CAP];
    char previous[CATALOG_LANGUAGES_CAP] = "";
    size_t used = 0;
    const char *cursor = codes;

    if (capacity == 0) return;
    output[0] = '\0';

    while (*cursor) {
        const char *start;
        const char *name;
        const char *separator;
        size_t token_length, separator_length, name_length;

        while (*cursor == ' ' || *cursor == ',') cursor++;
        if (!*cursor) break;
        start = cursor;
        while (*cursor && *cursor != ' ' && *cursor != ',') cursor++;
        token_length = (size_t)(cursor - start);
        if (token_length >= sizeof(token)) token_length = sizeof(token) - 1;
        memcpy(token, start, token_length);
        token[token_length] = '\0';

        if (strcmp(token, previous) == 0) continue;
        strcpy(previous, token);
        name = language_name(token, lang);
        separator = used ? ", " : "";
        separator_length = strlen(separator);
        name_length = strlen(name);
        if (used + separator_length + name_length >= capacity) break;
        memcpy(output + used, separator, separator_length);
        used += separator_length;
        memcpy(output + used, name, name_length);
        used += name_length;
        output[used] = '\0';
    }
}

static void txt_fitted(struct RastPort *rp, int x, int y, int pen, const char *text, int maxw)
{
    char fitted[CATALOG_PACKAGE_CAP + 80];
    int source_pos = 0, fitted_len = 0, fitted_width = 0;
    int ellipsis_width = txt_width("...");

    if (txt_width(text) <= maxw) {
        txt(rp, x, y, pen, text, maxw);
        return;
    }

    while (text[source_pos]) {
        int next_pos = source_pos;
        int glyph = next_glyph(text, &next_pos);
        int glyph_width = font_cond_w[glyph];
        int next_width = fitted_width
            ? fitted_width + 1 + glyph_width
            : glyph_width;

        if (next_width + 1 + ellipsis_width > maxw) break;
        memcpy(fitted + fitted_len, text + source_pos, (size_t)(next_pos - source_pos));
        fitted_len += next_pos - source_pos;
        fitted_width = next_width;
        source_pos = next_pos;
    }
    memcpy(fitted + fitted_len, "...", 4);
    txt(rp, x, y, pen, fitted, maxw);
}

static int draw_info_pair(struct RastPort *rp, int y, const char *label, const char *value)
{
    char heading[32];
    int label_width;

    sprintf(heading, "%s:", label);
    label_width = txt_width(heading);
    txt(rp, 164, y, 3, heading, label_width);
    txt_fitted(rp, 164 + label_width + 4, y, 5, value, 150 - label_width - 4);
    return y + 12;
}

static void draw_info(struct RastPort *rp, int sel, int lang)
{
    CatalogGame *game = &catalog.games[sel];
    char value[CATALOG_PACKAGE_CAP + 32];
    char languages[80];
    int y = 164;

    SetAPen(rp, 1);
    RectFill(rp, 158, 144, 313, 233);
    txt(rp, 164, 148, 6, game->title, 150);
    SetAPen(rp, 2);
    RectFill(rp, 164, 159, 307, 159);

    if (game->publisher[0]) {
        y = draw_info_pair(rp, y, ui_str[lang][STR_PUBLISHER], game->publisher);
    }
    if (game->developer[0]) {
        y = draw_info_pair(rp, y, ui_str[lang][STR_DEVELOPER], game->developer);
    }
    if (game->year[0] || game->players[0]) {
        if (game->year[0]) {
            if (game->players[0]) {
                sprintf(value, "%s / %s %s", game->year, game->players,
                        strcmp(game->players, "1") == 0
                            ? ui_str[lang][STR_PLAYER]
                            : ui_str[lang][STR_PLAYERS]);
            } else {
                sprintf(value, "%s", game->year);
            }
            y = draw_info_pair(rp, y, ui_str[lang][STR_YEAR], value);
        } else {
            sprintf(value, "%s", game->players);
            y = draw_info_pair(
                rp,
                y,
                strcmp(game->players, "1") == 0
                    ? ui_str[lang][STR_PLAYER]
                    : ui_str[lang][STR_PLAYERS],
                value
            );
        }
    }
    if (game->languages[0]) {
        format_languages(game->languages, lang, languages, sizeof(languages));
        y = draw_info_pair(rp, y, ui_str[lang][STR_LANGUAGE], languages);
    }
    if (game->first_package[0]) {
        y = draw_info_pair(rp, y, ui_str[lang][STR_WHDLOAD], game->first_package);
    }
    if (game->package_count > 1) {
        sprintf(value, "+%d %s", game->package_count - 1, ui_str[lang][STR_PACKAGES]);
        txt_fitted(rp, 164, y, 5, value, 150);
    }
    dither_corner(rp, 313, 144, -1,  1);
    dither_corner(rp, 313, 233, -1, -1);
}

static void draw_counter(struct RastPort *rp, int sel)
{
    char buf[24];
    SetAPen(rp, 0);
    RectFill(rp, 240, 0, 319, 11);
    sprintf(buf, "%04d / %04d", sel + 1, catalog.count);
    txt(rp, 316 - txt_width(buf), 2, 4, buf, 80);
}

static void make_visible(int *top, int sel)
{
    int max_top = catalog.count > ROWS ? catalog.count - ROWS : 0;
    if (sel < *top) *top = sel;
    if (sel >= *top + ROWS) *top = sel - (ROWS - 1);
    if (*top > max_top) *top = max_top;
    if (*top < 0) *top = 0;
}

static UBYTE read_joy2(void)
{
    UWORD j = JOY1DAT;
    UBYTE dir = 0;

    if (((j >> 8) ^ (j >> 9)) & 1) dir |= JOY_UP;
    if ((j ^ (j >> 1)) & 1)        dir |= JOY_DOWN;
    if ((j >> 9) & 1)              dir |= JOY_LEFT;
    if ((j >> 1) & 1)              dir |= JOY_RIGHT;
    return dir;
}

static int fold_char(const char *s, int *pos)
{
    int g = next_glyph(s, pos);          /* 0..96 */
    if (g == 96) g = 95;                 /* N con tilde mayuscula -> minuscula */
    if (g >= 'A' - 32 && g <= 'Z' - 32) g += 32;
    return g;
}

static int ci_strstr(const char *hay, const char *needle)
{
    int i = 0;
    if (!needle[0]) return 1;
    while (hay[i]) {
        int hi = i, ni = 0, ok = 1;
        while (needle[ni]) {
            if (!hay[hi]) return 0;
            if (fold_char(hay, &hi) != fold_char(needle, &ni)) { ok = 0; break; }
        }
        if (ok) return 1;
        next_glyph(hay, &i);
    }
    return 0;
}

static int find_title(const char *query, int start)
{
    int i;
    if (!query[0]) return -1;
    for (i = 0; i < catalog.count; i++) {
        int idx = (start + i) % catalog.count;
        if (ci_strstr(catalog.games[idx].title, query)) return idx;
    }
    return -1;
}

static void draw_cover(struct RastPort *rp, int lang)
{
    const char *msg = ui_str[lang][STR_NO_COVER];
    int w = txt_width(msg);

    SetAPen(rp, 1);
    RectFill(rp, 158, 16, 313, 135);
    dither_corner(rp, 158,  16,  1,  1);
    dither_corner(rp, 313,  16, -1,  1);
    dither_corner(rp, 158, 135,  1, -1);
    dither_corner(rp, 313, 135, -1, -1);
    txt(rp, 156 + (160 - w) / 2, 14 + (124 - 7) / 2, 2, msg, w);
}

struct KeyHint {
    const char *key;
    const char *label;
};

static const struct KeyHint footer_hints[2][5] = {
    { {"ARR/ABJ", "Mover"}, {"IZQ/DER", "Pag"}, {"F1", "Español"}, {"F2", "Buscar"}, {"ESC", "Salir"} },
    { {"UP/DN", "Move"},    {"L/R", "Page"}, {"F1", "English"}, {"F2", "Search"}, {"ESC", "Exit"} }
};

static const struct KeyHint search_hints[2][2] = {
    { {"ENTER", "Aceptar"}, {"ESC", "Cancelar"} },
    { {"ENTER", "Accept"},  {"ESC", "Cancel"} }
};

static void draw_hints(struct RastPort *rp, int x, int y, int w,
                       const struct KeyHint *h, int count)
{
    int i, total_w = 0, cx;

    for (i = 0; i < count; i++) {
        total_w += txt_width(h[i].key) + 3 + txt_width(h[i].label);
        if (i + 1 < count) total_w += 8;
    }
    cx = x + (w - total_w) / 2;
    for (i = 0; i < count; i++) {
        int kw = txt_width(h[i].key);
        int lw = txt_width(h[i].label);
        txt(rp, cx, y, 6, h[i].key, kw);
        cx += kw + 3;
        txt(rp, cx, y, 4, h[i].label, lw);
        cx += lw + 8;
    }
}

static void draw_search_box(struct RastPort *rp, const char *query, BOOL not_found, int lang)
{
    char disp[34];
    int len = strlen(query);
    if (len > 31) len = 31;
    memcpy(disp, query, len);
    disp[len] = '_';
    disp[len + 1] = 0;

    panel(rp, 56, 98, 208, 52);
    txt(rp, 64, 104, 6, ui_str[lang][STR_SEARCH_TITLE], 192);
    SetAPen(rp, 0);
    rounded_rect(rp, 64, 115, 255, 127);
    txt(rp, 67, 118, 5, disp, 186);
    if (not_found) {
        const char *nf = ui_str[lang][STR_NOT_FOUND];
        int nw = txt_width(nf);
        txt(rp, 56 + (208 - nw) / 2, 134, 6, nf, nw);
    } else {
        draw_hints(rp, 56, 134, 208, search_hints[lang], 2);
    }
}

static void draw_screen(struct RastPort *rp, int top, int sel, int lang)
{
    SetAPen(rp, 0); RectFill(rp, 0, 0, 319, 255);
    txt(rp, 6, 2, 6, "AG+ LAUNCHER alpha 0.1", 200);
    panel(rp, 4, 14, 148, 222);
    panel(rp, 156, 14, 160, 124);
    panel(rp, 156, 142, 160, 94);
    panel(rp, 4, 240, 312, 12);
    dither_edge(rp, 6, 242, 1);
    dither_edge(rp, 313, 242, -1);
    draw_hints(rp, 4, 242, 312, footer_hints[lang], 5);
    draw_list(rp, top, sel);
    draw_scrollbar(rp, top);
    draw_cover(rp, lang);
    draw_info(rp, sel, lang);
    draw_counter(rp, sel);
}

static void update_ui(
    struct RastPort *rp,
    int *top,
    int sel,
    int old_top,
    int old_sel,
    int lang
)
{
    make_visible(top, sel);
    if (*top != old_top) {
        draw_list(rp, *top, sel);
        draw_scrollbar(rp, *top);
    } else if (sel != old_sel) {
        draw_row(rp, *top, old_sel, sel);
        draw_row(rp, *top, sel, sel);
    }
    if (sel != old_sel) {
        draw_info(rp, sel, lang);
        draw_counter(rp, sel);
    }
}

int main(int argc, char **argv)
{
    struct NewScreen ns;
    struct NewWindow nw;
    struct Screen *scr = NULL;
    struct Window *win = NULL;
    struct RastPort *rp;
    struct IntuiMessage *msg;
    FILE *index_file;
    UWORD *blank = NULL;
    BOOL done = FALSE, searching = FALSE, not_found = FALSE;
    char query[32];
    char catalog_error[128];
    const char *index_path;
    int qlen = 0, saved_top = 0, saved_sel = 0, lang = 0;
    UBYTE joy, old_joy = 0;
    int joy_timer = 0;
    int top = 0, sel = 0, old_top, old_sel;
    int exit_code = 0;

    if (argc > 2) {
        fprintf(stderr, "Usage: aglauncher [games.idx]\n");
        return 1;
    }
    index_path = argc == 2 ? argv[1] : "games.idx";
    index_file = fopen(index_path, "r");
    if (!index_file) {
        fprintf(stderr, "Could not open game catalog: %s\n", index_path);
        return 1;
    }
    if (!catalog_read_json(index_file, &catalog, catalog_error, sizeof(catalog_error))) {
        fclose(index_file);
        fprintf(stderr, "Could not load game catalog: %s\n", catalog_error);
        return 1;
    }
    fclose(index_file);
    if (catalog.count > 6) sel = 6;

    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 33);
    GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 33);
    if (!IntuitionBase || !GfxBase) {
        fprintf(stderr, "Could not open required Amiga libraries\n");
        exit_code = 1;
        goto out;
    }

    font_chip = (UWORD *)AllocMem(FONT_BYTES, MEMF_CHIP);
    if (!font_chip) {
        fprintf(stderr, "Could not allocate chip memory for the font\n");
        exit_code = 1;
        goto out;
    }
    CopyMem((APTR)font_cond_rom, (APTR)font_chip, FONT_BYTES);

    memset(&ns, 0, sizeof(ns));
    ns.Width = 320; ns.Height = 256; ns.Depth = 5;
    ns.DetailPen = 0; ns.BlockPen = 1;
    ns.Type = CUSTOMSCREEN;
    ns.DefaultTitle = (UBYTE *)"aglauncher";
    scr = OpenScreen(&ns);
    if (!scr) {
        fprintf(stderr, "Could not open the Amiga screen\n");
        exit_code = 1;
        goto out;
    }
    ShowTitle(scr, FALSE);

    memset(&nw, 0, sizeof(nw));
    nw.Width = 320; nw.Height = 256;
    nw.DetailPen = 0; nw.BlockPen = 1;
    nw.IDCMPFlags = RAWKEY | VANILLAKEY;
    nw.Flags = BACKDROP | BORDERLESS | ACTIVATE | RMBTRAP | NOCAREREFRESH;
    nw.Type = CUSTOMSCREEN;
    nw.Screen = scr;
    win = OpenWindow(&nw);
    if (!win) {
        fprintf(stderr, "Could not open the launcher window\n");
        exit_code = 1;
        goto out;
    }

    blank = (UWORD *)AllocMem(16, MEMF_CHIP | MEMF_CLEAR);
    if (blank) SetPointer(win, blank, 1, 16, 0, 0);

    LoadRGB4(&scr->ViewPort, pal, 32);
    rp = win->RPort;
    SetDrMd(rp, JAM1);

    make_visible(&top, sel);
    draw_screen(rp, top, sel, lang);

    while (!done) {
        WaitTOF();
        while ((msg = (struct IntuiMessage *)GetMsg(win->UserPort)) != NULL) {
            ULONG cls = msg->Class;
            UWORD code = msg->Code;
            ReplyMsg((struct Message *)msg);

            if (searching) {
                if (cls == RAWKEY && !(code & 0x80)) {
                    if (code == KEY_ESC) {
                        searching = FALSE;
                        top = saved_top; sel = saved_sel;
                        draw_screen(rp, top, sel, lang);
                    } else if (code == KEY_F1) {
                        lang = !lang;
                        draw_screen(rp, top, sel, lang);
                        draw_search_box(rp, query, not_found, lang);
                    }
                } else if (cls == VANILLAKEY) {
                    if (code == 0x1B) {
                        searching = FALSE;
                        top = saved_top; sel = saved_sel;
                        draw_screen(rp, top, sel, lang);
                    } else if (code == 0x0D) {
                        searching = FALSE;
                        if (not_found || qlen == 0) {
                            top = saved_top; sel = saved_sel;
                        }
                        draw_screen(rp, top, sel, lang);
                    } else {
                        BOOL changed = FALSE;
                        if (code == 0x08) {
                            if (qlen > 0) { query[--qlen] = 0; changed = TRUE; }
                        } else if ((code >= 32 && code <= 126) || code == 0xF1 || code == 0xD1) {
                            if (qlen < 30) {
                                query[qlen++] = (char)code;
                                query[qlen] = 0;
                                changed = TRUE;
                            }
                        }
                        if (changed) {
                            old_top = top; old_sel = sel;
                            if (qlen == 0) {
                                not_found = FALSE;
                                top = saved_top; sel = saved_sel;
                            } else {
                                int match = find_title(query, saved_sel);
                                if (match >= 0) {
                                    not_found = FALSE;
                                    sel = match;
                                } else {
                                    not_found = TRUE;
                                }
                            }
                            update_ui(rp, &top, sel, old_top, old_sel, lang);
                            draw_search_box(rp, query, not_found, lang);
                        }
                    }
                }
                continue;
            }

            if (cls == VANILLAKEY) {
                if (code == 0x1B) done = TRUE;
                continue;
            }

            if (cls != RAWKEY || (code & 0x80)) continue;

            old_top = top; old_sel = sel;
            if (code == KEY_ESC)        done = TRUE;
            else if (code == KEY_F1)  { lang = !lang; draw_screen(rp, top, sel, lang); continue; }
            else if (code == KEY_F2)  {
                searching = TRUE;
                not_found = FALSE;
                qlen = 0;
                query[0] = 0;
                saved_top = top;
                saved_sel = sel;
                draw_search_box(rp, query, FALSE, lang);
                continue;
            }
            else if (code == KEY_UP)    { if (sel > 0) sel--; }
            else if (code == KEY_DOWN)  { if (sel < catalog.count - 1) sel++; }
            else if (code == KEY_RIGHT) { sel += ROWS; top += ROWS; if (sel > catalog.count - 1) sel = catalog.count - 1; }
            else if (code == KEY_LEFT)  { sel -= ROWS; top -= ROWS; if (sel < 0) sel = 0; }
            else continue;

            update_ui(rp, &top, sel, old_top, old_sel, lang);
        }

        if (searching) continue;

        joy = read_joy2();
        if (joy != old_joy) {
            old_joy = joy;
            joy_timer = 15;
        } else if (joy != 0) {
            if (--joy_timer > 0) joy = 0;
            else joy_timer = (joy & (JOY_LEFT | JOY_RIGHT)) ? 8 : 3;
        }
        if (joy) {
            old_top = top; old_sel = sel;
            if (joy & JOY_UP)         { if (sel > 0) sel--; }
            else if (joy & JOY_DOWN)  { if (sel < catalog.count - 1) sel++; }
            else if (joy & JOY_RIGHT) { sel += ROWS; top += ROWS; if (sel > catalog.count - 1) sel = catalog.count - 1; }
            else if (joy & JOY_LEFT)  { sel -= ROWS; top -= ROWS; if (sel < 0) sel = 0; }
            update_ui(rp, &top, sel, old_top, old_sel, lang);
        }
    }

out:
    if (win) {
        if (blank) ClearPointer(win);
        CloseWindow(win);
    }
    if (blank) FreeMem(blank, 16);
    if (scr) CloseScreen(scr);
    if (font_chip) FreeMem(font_chip, FONT_BYTES);
    if (GfxBase) CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    catalog_free(&catalog);
    return exit_code;
}
