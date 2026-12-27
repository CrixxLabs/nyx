#include "spotlight.h"
#include "compositor.h"
#include "font_aa.h"
#include "icons.h"
#include "appstore.h"
#include "spring.h"
#include "wm.h"
#include "apps.h"
#include "nyxfs.h"
#include "privacy.h"
#include "keyboard.h"
#include "config.h"

#define SP_QUERY_MAX 64
#define SP_MAX_RES   7
#define SP_W         560

typedef enum {
    SP_KIND_MATH = 0,
    SP_KIND_APP,
    SP_KIND_SETTINGS,
    SP_KIND_FILE,
    SP_KIND_CMD
} sp_kind_t;

typedef struct sp_result {
    sp_kind_t kind;
    int       score;
    int       id; /* win_id or settings tab or nyxfs index */
    char      title[44];
    char      sub[64];
    char      badge[16];
    char      cmd[48];
} sp_result_t;

static int         g_open  = 0;
static char        g_query[SP_QUERY_MAX];
static int         g_qlen  = 0;
static int         g_sel   = 0;
static sp_result_t g_res[SP_MAX_RES];
static int         g_rcount = 0;

static int sp_x(void) { return (gfx_width() - SP_W) / 2; }
static int sp_y(void) { return gfx_height() / 5; }

static char lc(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static size_t s_len(const char *s) {
    size_t n = 0;
    while (s && s[n] != '\0') n++;
    return n;
}

static void s_copy(char *dst, const char *src, size_t cap) {
    size_t i = 0;
    while (src && src[i] != '\0' && i + 1 < cap) { dst[i] = src[i]; i++; }
    if (cap > 0) dst[i] = '\0';
}

static int match_score(const char *hay, const char *needle) {
    if (!needle || needle[0] == '\0') return 1;
    if (!hay) return 0;

    size_t hl = s_len(hay), nl = s_len(needle);
    /* Prefix match */
    if (hl >= nl) {
        int ok = 1;
        for (size_t i = 0; i < nl; i++) {
            if (lc(hay[i]) != lc(needle[i])) { ok = 0; break; }
        }
        if (ok) return 100;
    }
    /* Word-start or substring match */
    for (size_t i = 0; i + nl <= hl; i++) {
        int ok = 1;
        for (size_t j = 0; j < nl; j++) {
            if (lc(hay[i + j]) != lc(needle[j])) { ok = 0; break; }
        }
        if (ok) return (i == 0 || hay[i - 1] == ' ' || hay[i - 1] == '/' || hay[i - 1] == '-') ? 80 : 50;
    }
    /* Simple fuzzy subsequence */
    size_t j = 0;
    for (size_t i = 0; i < hl && j < nl; i++) {
        if (lc(hay[i]) == lc(needle[j])) j++;
    }
    return (j == nl) ? 20 : 0;
}

/* --------------------------------------------------------------------------
 * Safe Recursive-Descent Integer Math Evaluator (depth cap <= 16)
 * -------------------------------------------------------------------------- */

typedef struct {
    const char *p;
    int         depth;
    int         err; /* 1=syntax, 2=div/0, 3=depth */
} math_ctx_t;

static int64_t parse_expr(math_ctx_t *m);

static void skip_ws(math_ctx_t *m) {
    while (*m->p == ' ' || *m->p == '\t') m->p++;
}

static int64_t parse_factor(math_ctx_t *m) {
    skip_ws(m);
    if (m->err) return 0;
    if (++m->depth > 16) { m->err = 3; return 0; }

    int64_t val = 0;
    if (*m->p == '-') {
        m->p++;
        val = -parse_factor(m);
    } else if (*m->p == '+') {
        m->p++;
        val = parse_factor(m);
    } else if (*m->p == '(') {
        m->p++;
        val = parse_expr(m);
        skip_ws(m);
        if (*m->p == ')') m->p++;
        else m->err = 1;
    } else if (*m->p >= '0' && *m->p <= '9') {
        while (*m->p >= '0' && *m->p <= '9') {
            val = val * 10 + (*m->p - '0');
            m->p++;
        }
    } else {
        m->err = 1;
    }
    m->depth--;
    return val;
}

static int64_t parse_term(math_ctx_t *m) {
    int64_t left = parse_factor(m);
    while (!m->err) {
        skip_ws(m);
        char op = *m->p;
        if (op != '*' && op != '/' && op != '%') break;
        m->p++;
        int64_t right = parse_factor(m);
        if (m->err) break;
        if ((op == '/' || op == '%') && right == 0) { m->err = 2; return 0; }
        if (op == '*') left *= right;
        else if (op == '/') left /= right;
        else left %= right;
    }
    return left;
}

static int64_t parse_expr(math_ctx_t *m) {
    int64_t left = parse_term(m);
    while (!m->err) {
        skip_ws(m);
        char op = *m->p;
        if (op != '+' && op != '-') break;
        m->p++;
        int64_t right = parse_term(m);
        if (m->err) break;
        if (op == '+') left += right;
        else left -= right;
    }
    return left;
}

static int looks_like_math(const char *q) {
    int has_digit = 0, has_op = 0;
    for (int i = 0; q[i] != '\0'; i++) {
        char c = q[i];
        if (c >= '0' && c <= '9') has_digit = 1;
        else if (c == '+' || c == '-' || c == '*' || c == '/' || c == '%') has_op = 1;
        else if (c != ' ' && c != '(' && c != ')') return 0;
    }
    return (has_digit && has_op);
}

static void fmt_i64(int64_t v, char *out, size_t cap) {
    if (cap < 3) return;
    int neg = (v < 0);
    uint64_t mag = neg ? (uint64_t)(-(v + 1)) + 1ULL : (uint64_t)v;
    char rev[24]; int r = 0, k = 0;
    if (mag == 0) rev[r++] = '0';
    else while (mag > 0 && r < 23) { rev[r++] = (char)('0' + (mag % 10)); mag /= 10; }
    if (neg && k + 1 < (int)cap) out[k++] = '-';
    while (r > 0 && k + 1 < (int)cap) out[k++] = rev[--r];
    out[k] = '\0';
}

/* --------------------------------------------------------------------------
 * Search Ranking
 * -------------------------------------------------------------------------- */

static void push_res(sp_result_t r) {
    if (r.score <= 0) return;
    int pos = g_rcount;
    if (pos >= SP_MAX_RES) {
        if (r.score <= g_res[SP_MAX_RES - 1].score) return;
        pos = SP_MAX_RES - 1;
    } else {
        g_rcount++;
    }
    while (pos > 0 && r.score > g_res[pos - 1].score) {
        g_res[pos] = g_res[pos - 1];
        pos--;
    }
    g_res[pos] = r;
}

static int is_elf_p(const char *p) {
    size_t l = s_len(p);
    return (l >= 4 && p[l-4]=='.' && p[l-3]=='e' && p[l-2]=='l' && p[l-1]=='f');
}

static int is_text_p(const char *p) {
    size_t l = s_len(p);
    return ((l >= 4 && p[l-4]=='.' && p[l-3]=='t' && p[l-2]=='x' && p[l-1]=='t') ||
            (l >= 5 && p[l-5]=='.' && p[l-4]=='c' && p[l-3]=='o' && p[l-2]=='n' && p[l-1]=='f'));
}

static void rebuild_results(void) {
    g_rcount = 0;

    /* 1. Inline safe math evaluator */
    if (g_qlen > 0 && looks_like_math(g_query)) {
        math_ctx_t m = { g_query, 0, 0 };
        int64_t ans = parse_expr(&m);
        skip_ws(&m);
        sp_result_t r;
        r.kind = SP_KIND_MATH; r.score = 200; r.id = 0;
        s_copy(r.badge, "CALC", sizeof(r.badge));
        s_copy(r.sub, g_query, sizeof(r.sub));
        r.cmd[0] = '\0';
        if (m.err == 2)      s_copy(r.title, "Err: div/0", sizeof(r.title));
        else if (m.err != 0 || *m.p != '\0') s_copy(r.title, "Err: syntax", sizeof(r.title));
        else {
            char nb[28]; fmt_i64(ans, nb, sizeof(nb));
            s_copy(r.title, nb, sizeof(r.title));
        }
        push_res(r);
    }

    /* 2. All 16 native apps (incl. App Store) */
    static const struct { int id; const char *name; const char *kw; const char *cap; } apps[16] = {
        { 0,  "Terminal",        "shell cli bash term cmd",       "ADMIN" },
        { 1,  "Files - NyxFS",   "explorer folder dir files",     "FS" },
        { 2,  "Privacy & Tasks", "caps tasks cr3 net kill",       "ADMIN" },
        { 3,  "Nyx Web",         "browser http url web net dns",  "NET" },
        { 4,  "Nyx Pad",         "editor notes text write pad",   "FS" },
        { 5,  "Nyx Calc",        "calculator math calc",          "LOCAL" },
        { 6,  "Settings",        "config theme wallpaper sound",  "FS" },
        { 7,  "About Nyx",       "version info specs system",     "LOCAL" },
        { 8,  "Nyx Monitor",     "cpu ram heap monitor stats",    "LOCAL" },
        { 9,  "Nyx Clock",       "timer stopwatch uptime clock",  "LOCAL" },
        { 10, "Nyx Draw",        "paint sketch canvas draw",      "LOCAL" },
        { 11, "Nyx Pkg",         "packages elf bin store app",    "FS" },
        { 12, "Nyx Vault",       "password secret crypto vault",  "FS" },
        { 13, "Nyx Viewer",      "hex dump read inspect viewer",  "FS" },
        { 14, "Nyx Backup",      "snapshot restore backup conf",  "FS" },
        { 15, "App Store",       "store install get apps market", "FS" },
    };
    for (int i = 0; i < 16; i++) {
        int s1 = match_score(apps[i].name, g_query);
        int s2 = match_score(apps[i].kw, g_query);
        int sc = (s1 > s2) ? s1 : s2;
        if (sc > 0) {
            sp_result_t r;
            r.kind = SP_KIND_APP; r.score = sc + 10; r.id = apps[i].id;
            s_copy(r.title, apps[i].name, sizeof(r.title));
            s_copy(r.sub, "Open application", sizeof(r.sub));
            const char *bdg = apps[i].cap;
            if (i == 3 && ghost_mode_enabled()) bdg = "GHOST";
            s_copy(r.badge, bdg, sizeof(r.badge));
            r.cmd[0] = '\0';
            push_res(r);
        }
    }

    /* 3. Settings Hub tabs */
    if (g_qlen > 0) {
        static const char *const stabs[7] = {
            "System & Display", "Account & Lock", "Privacy & Caps",
            "Network", "Sound", "Storage & Recovery", "About"
        };
        for (int t = 0; t < 7; t++) {
            int sc = match_score(stabs[t], g_query);
            if (sc > 0) {
                sp_result_t r;
                r.kind = SP_KIND_SETTINGS; r.score = sc + 5; r.id = t;
                s_copy(r.title, stabs[t], sizeof(r.title));
                s_copy(r.sub, "Settings Hub tab", sizeof(r.sub));
                s_copy(r.badge, "SET", sizeof(r.badge));
                r.cmd[0] = '\0';
                push_res(r);
            }
        }
    }

    /* 4. Live NyxFS v2 files & dirs */
    if (g_qlen > 0) {
        for (int i = 0; i < NYXFS_MAX_NODES; i++) {
            const nyxfs_node_t *n = nyxfs_get_node((size_t)i);
            if (!n || n->type == NYXFS_FREE) continue;
            int sc = match_score(n->path, g_query);
            if (sc > 0) {
                sp_result_t r;
                r.kind = SP_KIND_FILE; r.score = sc; r.id = i;
                s_copy(r.title, n->path, sizeof(r.title));
                s_copy(r.sub, (n->type == NYXFS_DIR) ? "Open folder in Files"
                            : (is_elf_p(n->path) ? "Run ELF64 in Terminal"
                            : (is_text_p(n->path) ? "Edit in Nyx Pad" : "Inspect in Nyx Viewer")),
                       sizeof(r.sub));
                s_copy(r.badge, (n->type == NYXFS_DIR) ? "DIR" : "FILE", sizeof(r.badge));
                r.cmd[0] = '\0';
                push_res(r);
            }
        }
    }

    /* 5. Built-in quick system commands */
    static const struct { const char *cmd; const char *desc; } cmds[6] = {
        { "ghost on",    "Enable 3-layer Ghost Mode kill-switch" },
        { "ghost off",   "Disable Ghost Mode" },
        { "lock",        "Lock screen (requires PIN)" },
        { "setup",       "Launch OOBE Setup Wizard" },
        { "disk-status", "Show NyxFS v2 storage status" },
        { "cap-test",    "Demo non-blocking Permission Request modal" },
    };
    for (int i = 0; i < 6; i++) {
        int sc = match_score(cmds[i].cmd, g_query);
        if (sc > 0) {
            sp_result_t r;
            r.kind = SP_KIND_CMD; r.score = sc + 2; r.id = i;
            s_copy(r.title, cmds[i].cmd, sizeof(r.title));
            s_copy(r.sub, cmds[i].desc, sizeof(r.sub));
            s_copy(r.badge, "CMD", sizeof(r.badge));
            s_copy(r.cmd, cmds[i].cmd, sizeof(r.cmd));
            push_res(r);
        }
    }

    if (g_sel >= g_rcount) g_sel = 0;
}

static void exec_result(int idx) {
    if (idx < 0 || idx >= g_rcount) return;
    sp_result_t r = g_res[idx];
    spotlight_close();

    if (r.kind == SP_KIND_APP) {
        wm_open_or_focus(r.id);
    } else if (r.kind == SP_KIND_SETTINGS) {
        apps_open_settings_tab(r.id);
    } else if (r.kind == SP_KIND_FILE) {
        const nyxfs_node_t *n = nyxfs_get_node((size_t)r.id);
        if (!n) return;
        if (n->type == NYXFS_DIR) apps_open_files_dir(n->path);
        else if (is_elf_p(n->path)) {
            char cmd[NYXFS_MAX_PATH + 8];
            size_t p = 0;
            const char *pre = "exec ";
            while (pre[p]) { cmd[p] = pre[p]; p++; }
            s_copy(cmd + p, n->path, sizeof(cmd) - p);
            apps_run_in_term(cmd);
        } else if (is_text_p(n->path)) apps_open_in_pad(n->path);
        else apps_open_in_viewer(n->path);
    } else if (r.kind == SP_KIND_CMD) {
        apps_run_in_term(r.cmd);
    } else if (r.kind == SP_KIND_MATH) {
        apps_run_in_term(r.title);
    }
}

void spotlight_open(void) {
    g_open = 1; g_qlen = 0; g_query[0] = '\0'; g_sel = 0;
    rebuild_results();
    wm_request_redraw();
}

void spotlight_close(void) {
    g_open = 0;
    wm_request_redraw();
}

void spotlight_toggle(void) {
    if (g_open) spotlight_close();
    else spotlight_open();
}

int spotlight_is_open(void) {
    return g_open;
}

void spotlight_draw(int mx, int my) {
    if (!g_open) return;
    int lt = gfx_is_light();
    int r = gfx_radius(14);
    int x = sp_x(), y = sp_y();
    int row_h = 42;
    int h = 58 + (g_rcount > 0 ? g_rcount * row_h + 10 : 38);
    uint32_t acc = og_accent(), acc_soft = og_accent_soft_ui();

    gfx_rect_alpha(0, 0, gfx_width(), gfx_height(), lt ? 0x1E293B : 0x050508, lt ? 52 : 100);
    gfx_shadow_rounded(x, y, SP_W, h, r, 14, lt ? 68 : 160);
    gfx_frosted_rect(x, y, SP_W, h, r, og_glass_bg(), gfx_glass_alpha(lt ? 190 : 210));
    gfx_rect_alpha(x + r, y + 1, SP_W - r * 2, 1, 0xFFFFFF, lt ? 235 : 80);
    gfx_rounded_outline_alpha(x, y, SP_W, h, r, lt ? 0xFFFFFF : og_border_strong(), lt ? 210 : 175);

    icon_search(x + 28, y + 26, acc);

    gfx_text(x + 50, y + 18, (g_qlen > 0) ? g_query : "Search apps, files, settings, commands, or math...",
             (g_qlen > 0) ? og_ink() : og_ink_dim(), &g_font_ui_bold);
    if (g_qlen > 0) {
        int cx = x + 50 + gfx_text_measure(g_query, &g_font_ui_bold) + 2;
        gfx_rounded_rect(cx, y + 18, 2, 16, 1, acc, 240);
    }

    gfx_text(x + SP_W - 58, y + 20, "ESC", og_ink_dim(), &g_font_mono);
    gfx_rect_alpha(x + 14, y + 50, SP_W - 28, 1, og_border_col(), 180);

    if (g_rcount == 0) {
        gfx_text(x + 24, y + 66, "No matching results.", og_ink_muted(), &g_font_ui);
        return;
    }

    for (int i = 0; i < g_rcount; i++) {
        int ry = y + 56 + i * row_h;
        int hov = (mx >= x + 8 && mx < x + SP_W - 8 && my >= ry && my < ry + row_h - 4);
        int active = (i == g_sel || hov);
        if (active) {
            gfx_rounded_rect(x + 8, ry, SP_W - 16, row_h - 4, 8, acc_soft, 215);
            gfx_rounded_outline_alpha(x + 8, ry, SP_W - 16, row_h - 4, 8, acc, 170);
        }
        gfx_text_clipped(x + 20, ry + 5, SP_W - 110, g_res[i].title, og_ink(), &g_font_ui_bold);
        gfx_text_clipped(x + 20, ry + 21, SP_W - 110, g_res[i].sub, og_ink_muted(), &g_font_ui);

        uint32_t bcol = lt ? 0x059669 : OG_OK_GREEN;
        if (g_res[i].badge[0] == 'N' && g_res[i].badge[1] == 'E') bcol = lt ? 0xE11D48 : 0xFF2855;
        else if (g_res[i].badge[0] == 'F' && g_res[i].badge[1] == 'S') bcol = lt ? 0x0284C7 : 0x38BDF8;
        else if (g_res[i].badge[0] == 'G') bcol = lt ? 0xD97706 : 0xFBBF24;
        gfx_rounded_rect(x + SP_W - 76, ry + 10, 56, 18, 5, og_tile_bg(), 235);
        gfx_rounded_outline_alpha(x + SP_W - 76, ry + 10, 56, 18, 5, bcol, 160);
        int bw = gfx_text_measure(g_res[i].badge, &g_font_mono);
        gfx_text(x + SP_W - 76 + (56 - bw) / 2, ry + 12, g_res[i].badge, bcol, &g_font_mono);
    }
}

void spotlight_handle_click(int mx, int my) {
    if (!g_open) return;
    int x = sp_x(), y = sp_y(), row_h = 42;
    int h = 58 + (g_rcount > 0 ? g_rcount * row_h + 10 : 38);
    if (mx < x || mx >= x + SP_W || my < y || my >= y + h) {
        spotlight_close();
        return;
    }
    for (int i = 0; i < g_rcount; i++) {
        int ry = y + 58 + i * row_h;
        if (my >= ry && my < ry + row_h - 4) { exec_result(i); return; }
    }
}

void spotlight_handle_key(char key) {
    if (!g_open) return;
    if (key == KEY_ESC) { spotlight_close(); return; }
    if (key == KEY_UP) {
        if (g_rcount > 0) g_sel = (g_sel - 1 + g_rcount) % g_rcount;
        wm_request_redraw();
        return;
    }
    if (key == KEY_DOWN) {
        if (g_rcount > 0) g_sel = (g_sel + 1) % g_rcount;
        wm_request_redraw();
        return;
    }
    if (key == '\n') { exec_result(g_sel); return; }
    if (key == '\b') {
        if (g_qlen > 0) { g_query[--g_qlen] = '\0'; rebuild_results(); wm_request_redraw(); }
        return;
    }
    if (key >= 0x20 && key <= 0x7E && g_qlen + 1 < SP_QUERY_MAX) {
        g_query[g_qlen++] = key;
        g_query[g_qlen] = '\0';
        g_sel = 0;
        rebuild_results();
        wm_request_redraw();
    }
}
