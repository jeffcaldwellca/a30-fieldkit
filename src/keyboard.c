#include "keyboard.h"
#include "gfx.h"
#include <stdio.h>
#include <string.h>

typedef struct { const char *label; kb_action act; } kb_key;
#define KMAX 12

static kb_key layout[KB_LAYERS][4][KMAX];
static int rowlen[KB_LAYERS][4];
static const char *layer_name[KB_LAYERS] = {"abc", "ABC", "keys"};
static char labels[KB_LAYERS][4][KMAX][4];

static void fill_chars(int layer, int row, const char *chars) {
    int n = (int)strlen(chars);
    for (int i = 0; i < n && i < KMAX; i++) {
        labels[layer][row][i][0] = chars[i];
        labels[layer][row][i][1] = 0;
        layout[layer][row][i] = (kb_key){labels[layer][row][i], {KA_CHAR, (uint8_t)chars[i], 0, FK_KEY_NONE, NULL}};
    }
    rowlen[layer][row] = n;
}

static void add_key(int layer, int row, const char *label, fk_key key) {
    int i = rowlen[layer][row]++;
    layout[layer][row][i] = (kb_key){label, {KA_KEY, 0, 0, key, NULL}};
}

static void add_ctrl(int layer, int row, const char *label, char ch) {
    int i = rowlen[layer][row]++;
    layout[layer][row][i] = (kb_key){label, {KA_CHAR, (uint8_t)ch, 1, FK_KEY_NONE, NULL}};
}

static void build(void) {
    static int built;
    if (built) return;
    built = 1;
    fill_chars(0, 0, "1234567890-=");
    fill_chars(0, 1, "qwertyuiop[]");
    fill_chars(0, 2, "asdfghjkl;'\\");
    fill_chars(0, 3, "zxcvbnm,./`");
    fill_chars(1, 0, "!@#$%^&*()_+");
    fill_chars(1, 1, "QWERTYUIOP{}");
    fill_chars(1, 2, "ASDFGHJKL:\"|");
    fill_chars(1, 3, "ZXCVBNM<>?~");
    static const char *names[] = {"Esc", "Tab", "Home", "End", "PgUp", "PgDn", "Del", "Ins"};
    static const fk_key keys[] = {FK_KEY_ESC, FK_KEY_TAB, FK_KEY_HOME, FK_KEY_END,
                                  FK_KEY_PGUP, FK_KEY_PGDN, FK_KEY_DEL, FK_KEY_INS};
    for (int i = 0; i < 8; i++) add_key(2, 0, names[i], keys[i]);
    static const char *cn[] = {"^C", "^D", "^Z", "^L", "^R", "^A", "^E", "^U", "^W"};
    static const char cc[] = "cdzlraeuw";
    for (int i = 0; i < 9; i++) add_ctrl(2, 1, cn[i], cc[i]);
    static const char *fn[] = {"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10"};
    for (int i = 0; i < 10; i++) add_key(2, 2, fn[i], (fk_key)(FK_KEY_F1 + i));
    add_key(2, 3, "\xe2\x86\x90", FK_KEY_LEFT);   /* arrows (drawn as < v ^ >) */
    add_key(2, 3, "\xe2\x86\x93", FK_KEY_DOWN);
    add_key(2, 3, "\xe2\x86\x91", FK_KEY_UP);
    add_key(2, 3, "\xe2\x86\x92", FK_KEY_RIGHT);
}

void kb_init(kb_state *k) {
    build();
    memset(k, 0, sizeof *k);
    k->visible = 1;
}

static int row_len(const kb_state *k, const fk_config *cfg, int row) {
    if (row == 4) return cfg->nquick > 0 ? cfg->nquick : 1;
    return rowlen[k->layer][row];
}

static void clamp_col(kb_state *k, const fk_config *cfg) {
    int n = row_len(k, cfg, k->row);
    if (k->col >= n) k->col = n - 1;
    if (k->col < 0) k->col = 0;
}

static kb_out one_key(fk_key key) {
    kb_out o = {0};
    o.act[0] = (kb_action){KA_KEY, 0, 0, key, NULL};
    o.nact = 1;
    return o;
}

static kb_out one_char(uint32_t ch, int ctrl) {
    kb_out o = {0};
    o.act[0] = (kb_action){KA_CHAR, ch, ctrl, FK_KEY_NONE, NULL};
    o.nact = 1;
    return o;
}

static kb_out type_selected(kb_state *k, const fk_config *cfg) {
    kb_out o = {0};
    if (k->row == 4) {
        if (cfg->nquick <= 0 || !cfg->quick[k->col][0]) return o;
        o.act[0] = (kb_action){KA_STRING, 0, 0, FK_KEY_NONE, cfg->quick[k->col]};
        o.nact = 1;
        return o;
    }
    kb_action a = layout[k->layer][k->row][k->col].act;
    int capital = k->layer == 1 && a.kind == KA_CHAR && a.ch >= 'A' && a.ch <= 'Z';
    if (a.kind == KA_CHAR && k->ctrl) {
        a.ctrl = 1;
        if (a.ch >= 'A' && a.ch <= 'Z') a.ch += 'a' - 'A';
    }
    k->ctrl = 0;
    /* One capital at a time, like a phone keyboard; symbols keep the ABC layer. */
    if (capital) k->layer = 0;
    o.act[0] = a;
    o.nact = 1;
    return o;
}

kb_out kb_press(kb_state *k, fk_button b, const fk_config *cfg) {
    kb_out o = {0};
    build();
    if (b == FK_BTN_SELECT) { k->visible = !k->visible; o.toggled = 1; return o; }
    if (b == FK_BTN_Y) return one_key(FK_KEY_TAB);
    if (b == FK_BTN_START) return one_key(FK_KEY_ENTER);
    if (b == FK_BTN_R2) return one_key(FK_KEY_ESC);
    if (b == FK_BTN_B) return one_key(FK_KEY_BACKSPACE);
    if (b == FK_BTN_X) return one_char(' ', 0);
    if (!k->visible) {
        switch (b) {
        case FK_BTN_UP: return one_key(FK_KEY_UP);
        case FK_BTN_DOWN: return one_key(FK_KEY_DOWN);
        case FK_BTN_LEFT: return one_key(FK_KEY_LEFT);
        case FK_BTN_RIGHT: return one_key(FK_KEY_RIGHT);
        case FK_BTN_L1: o.scroll = -1; return o;
        case FK_BTN_R1: o.scroll = 1; return o;
        case FK_BTN_L2: return one_char('c', 1);
        default: return o;
        }
    }
    switch (b) {
    case FK_BTN_UP:    k->row = (k->row + KB_ROWS - 1) % KB_ROWS; clamp_col(k, cfg); break;
    case FK_BTN_DOWN:  k->row = (k->row + 1) % KB_ROWS; clamp_col(k, cfg); break;
    case FK_BTN_LEFT:  { int n = row_len(k, cfg, k->row); k->col = (k->col + n - 1) % n; break; }
    case FK_BTN_RIGHT: { int n = row_len(k, cfg, k->row); k->col = (k->col + 1) % n; break; }
    case FK_BTN_L1:    k->layer = (k->layer + KB_LAYERS - 1) % KB_LAYERS; clamp_col(k, cfg); break;
    case FK_BTN_R1:    k->layer = (k->layer + 1) % KB_LAYERS; clamp_col(k, cfg); break;
    case FK_BTN_L2:    k->ctrl = !k->ctrl; break;
    case FK_BTN_A:     return type_selected(k, cfg);
    default: break;
    }
    return o;
}

#define ROW_H 22
int kb_height_px(void) { return KB_ROWS * ROW_H + 4; }

static void draw_key(fk_canvas *c, int x, int y, int w, const char *label, int sel) {
    uint32_t bg = sel ? FK_ACCENT : 0x1E252C, fg = sel ? 0x0B0F12 : FK_FG;
    gfx_fill(c, x + 1, y + 1, w - 2, ROW_H - 2, bg);
    int cols = 0;
    for (const char *p = label; *p;) { utf8_next(&p); cols++; }
    int tx = x + (w - cols * FK_CELL_W) / 2;
    if (tx < x + 2) tx = x + 2;
    /* Clip long labels to the key width. */
    char buf[32];
    int maxc = (w - 4) / FK_CELL_W;
    const char *p = label; int i = 0, n = 0;
    while (*p && n < maxc && i < 28) { const char *q = p; utf8_next(&p); while (q < p) buf[i++] = *q++; n++; }
    buf[i] = 0;
    gfx_text(c, tx, y + 3, buf, fg, bg);
}

void kb_draw(const kb_state *k, fk_canvas *c, const fk_config *cfg) {
    build();
    int y0 = c->h - kb_height_px();
    gfx_fill(c, 0, y0, c->w, kb_height_px(), 0x0B0F12);
    for (int r = 0; r < 4; r++) {
        int n = rowlen[k->layer][r];
        int w = c->w / KMAX;
        int x0 = (c->w - n * w) / 2;
        for (int i = 0; i < n; i++)
            draw_key(c, x0 + i * w, y0 + 2 + r * ROW_H, w, layout[k->layer][r][i].label,
                     k->row == r && k->col == i);
    }
    int qy = y0 + 2 + 4 * ROW_H;
    char tag[24];
    snprintf(tag, sizeof tag, "%s%s", layer_name[k->layer], k->ctrl ? " CTRL" : "");
    gfx_text(c, 4, qy + 3, tag, k->ctrl ? FK_WARN : FK_DIM, 0x0B0F12);
    int nq = cfg->nquick > 0 ? cfg->nquick : 1;
    int qx = 80, qw = (c->w - qx - 4) / nq;
    for (int i = 0; i < nq; i++)
        draw_key(c, qx + i * qw, qy, qw, cfg->nquick > 0 ? cfg->quick[i] : "-", k->row == 4 && k->col == i);
}
