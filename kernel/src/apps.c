#include "apps.h"
#include "wm.h"
#include "compositor.h"
#include "font_aa.h"
#include "framebuffer.h"
#include "shell.h"
#include "nyxfs.h"
#include "sched.h"
#include "caps.h"
#include "pmm.h"
#include "heap.h"
#include "vmm.h"
#include "idt.h"
#include "ata.h"
#include "net.h"
#include "http.h"
#include "audio.h"
#include "hw_probe.h"
#include "config.h"
#include "privacy.h"
#include "crypto.h"
#include "elf.h"

extern uint8_t __kernel_start[];
extern uint8_t __kernel_end[];

static int a_streq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static size_t a_strlen(const char *s) {
    size_t n = 0;
    while (s && s[n] != '\0') n++;
    return n;
}

static void a_copy(char *dst, const char *src, size_t max_len) {
    size_t i = 0;
    while (src && src[i] != '\0' && i + 1 < max_len) {
        dst[i] = src[i];
        i++;
    }
    if (max_len > 0) dst[i] = '\0';
}

static void a_append(char *dst, size_t cap, size_t *pos, const char *s) {
    while (s && *s && *pos + 1 < cap) {
        dst[(*pos)++] = *s++;
    }
    if (cap > 0) dst[*pos] = '\0';
}

static int a_starts(const char *s, const char *p) {
    while (*p) {
        if (*s != *p) return 0;
        s++; p++;
    }
    return 1;
}

static void a_append_dec(char *dst, size_t cap, size_t *pos, uint64_t v) {
    char rev[24];
    int r = 0;
    if (v == 0) rev[r++] = '0';
    else {
        while (v > 0 && r < 23) {
            rev[r++] = (char)('0' + (v % 10));
            v /= 10;
        }
    }
    while (r > 0 && *pos + 1 < cap) dst[(*pos)++] = rev[--r];
    if (cap > 0) dst[*pos] = '\0';
}

static int is_elf_path(const char *path) {
    if (!path) return 0;
    int len = (int)a_strlen(path);
    return (len >= 4 &&
            path[len - 4] == '.' &&
            path[len - 3] == 'e' &&
            path[len - 2] == 'l' &&
            path[len - 1] == 'f');
}

static int ci_starts(const char *s, const char *p) {
    while (*p) {
        char a = *s;
        char b = *p;
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b) return 0;
        s++;
        p++;
    }
    return 1;
}

static void draw_btn(int x, int y, int w, int h, const char *lbl, int primary) {
    uint32_t acc = og_accent();
    gfx_rounded_rect(x, y, w, h, 6, primary ? og_accent_soft() : OG_SURFACE_ELEVATED, 240);
    gfx_rounded_outline(x, y, w, h, 6, primary ? acc : OG_BORDER_LIGHT);
    int tw = gfx_text_measure(lbl, &g_font_ui_bold);
    gfx_text(x + (w - tw) / 2, y + (h - 14) / 2 - 1, lbl, OG_TEXT, &g_font_ui_bold);
}

static void draw_bar(int x, int y, int w, int h, uint64_t used, uint64_t total) {
    gfx_rounded_rect(x, y, w, h, h / 2, 0x1E1E28, 255);
    if (total == 0) return;
    int fill = (int)((used * (uint64_t)w) / total);
    if (fill < h && used > 0) fill = h;
    if (fill > w) fill = w;
    if (fill > 0) gfx_rounded_rect(x, y, fill, h, h / 2, og_accent_glow(), 255);
}

/* ==========================================================================
 * APP 0: Terminal
 * ========================================================================== */

#define TERM_MAX_LINES 96
#define TERM_MAX_COLS  112
#define TERM_INPUT_MAX 112

static char   g_term_lines[TERM_MAX_LINES][TERM_MAX_COLS + 1];
static int    g_term_line_count = 0;
static int    g_term_cur_col    = 0;
static char   g_term_input[TERM_INPUT_MAX];
static size_t g_term_input_len  = 0;

static void term_clear(void) {
    for (int i = 0; i < TERM_MAX_LINES; i++) g_term_lines[i][0] = '\0';
    g_term_line_count = 1;
    g_term_cur_col    = 0;
}

static void term_newline(void) {
    if (g_term_line_count < TERM_MAX_LINES) {
        g_term_line_count++;
    } else {
        for (int i = 1; i < TERM_MAX_LINES; i++) {
            for (int c = 0; c <= TERM_MAX_COLS; c++) {
                g_term_lines[i - 1][c] = g_term_lines[i][c];
            }
        }
    }
    g_term_lines[g_term_line_count - 1][0] = '\0';
    g_term_cur_col = 0;
}

static void term_capture_char(char c) {
    if (c == '\r') return;
    if (c == '\n') { term_newline(); return; }
    if (c == '\b') {
        if (g_term_cur_col > 0) {
            g_term_cur_col--;
            g_term_lines[g_term_line_count - 1][g_term_cur_col] = '\0';
        }
        return;
    }
    if (c == '\t') { term_capture_char(' '); term_capture_char(' '); return; }
    if (g_term_cur_col >= TERM_MAX_COLS) term_newline();
    if (c >= 0x20 && c <= 0x7E) {
        g_term_lines[g_term_line_count - 1][g_term_cur_col++] = c;
        g_term_lines[g_term_line_count - 1][g_term_cur_col]   = '\0';
    }
}

static void term_append_str(const char *s) {
    while (s && *s) term_capture_char(*s++);
}

void apps_run_in_term(const char *cmd) {
    if (!cmd || cmd[0] == '\0') return;
    wm_open_or_focus(0);
    term_append_str("nyx> ");
    term_append_str(cmd);
    term_newline();
    fb_set_capture_hook(term_capture_char);
    shell_execute(cmd);
    fb_set_capture_hook(0);
    wm_request_redraw();
}

static void term_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    uint32_t acc_glow = og_accent_glow();
    int pad = 14;
    gfx_rounded_rect(cx + pad, cy + pad, cw - pad * 2, ch - pad * 2, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, cy + pad, cw - pad * 2, ch - pad * 2, 8, 0x24242E);

    int line_h = g_font_mono.line_height;
    int vis_rows = (ch - pad * 2 - 44) / line_h;
    if (vis_rows < 1) vis_rows = 1;
    int start = (g_term_line_count > vis_rows) ? (g_term_line_count - vis_rows) : 0;

    int py = cy + pad + 12;
    int max_px = cw - pad * 2 - 28;
    for (int i = start; i < g_term_line_count; i++) {
        const char *line = g_term_lines[i];
        uint32_t col = OG_TEXT;
        if (line[0] == ' ' && line[1] == ' ' && line[2] == '[') {
            if (line[3] == 'D' || line[3] == 'E') col = acc_glow;
            else if (line[3] == 'O') col = OG_OK_GREEN;
        } else if (line[0] == '[' && line[1] == 'D') {
            col = acc_glow;
        } else if (line[0] == 'n' && line[1] == 'y' && line[2] == 'x' && line[3] == '>') {
            col = acc_glow;
        }
        gfx_text_clipped(cx + pad + 14, py, max_px, line, col, &g_font_mono);
        py += line_h;
    }

    int input_y = cy + ch - pad - 24;
    gfx_rect_alpha(cx + pad + 10, input_y - 8, cw - pad * 2 - 20, 1, 0x24242E, 255);
    gfx_text(cx + pad + 14, input_y, "nyx> ", acc_glow, &g_font_mono);
    int prompt_w = gfx_text_measure("nyx> ", &g_font_mono);
    gfx_text_clipped(cx + pad + 14 + prompt_w, input_y, max_px - prompt_w,
                     g_term_input, OG_TEXT, &g_font_mono);

    int cur_x = cx + pad + 14 + prompt_w + gfx_text_measure(g_term_input, &g_font_mono) + 1;
    if (cur_x + 7 < cx + cw - pad - 10) {
        gfx_rounded_rect(cur_x, input_y + 1, 7, 13, 2, acc_glow, 230);
    }
}

static void term_key(win_t *w, char key) {
    (void)w;
    if (key == '\b') {
        if (g_term_input_len > 0) g_term_input[--g_term_input_len] = '\0';
        return;
    }
    if (key == '\n') {
        g_term_input[g_term_input_len] = '\0';
        term_append_str("nyx> ");
        term_append_str(g_term_input);
        term_newline();

        if (a_streq(g_term_input, "clear")) {
            term_clear();
        } else if (a_streq(g_term_input, "gui")) {
            term_append_str("  Already running Obsidian Glass 2.5. Press ESC for CLI.\n");
        } else if (a_streq(g_term_input, "exit")) {
            wm_request_exit();
        } else if (g_term_input_len > 0) {
            fb_set_capture_hook(term_capture_char);
            shell_execute(g_term_input);
            fb_set_capture_hook(0);
        }
        g_term_input_len = 0;
        g_term_input[0]  = '\0';
        return;
    }
    if (key >= 0x20 && key <= 0x7E && g_term_input_len < TERM_INPUT_MAX - 1) {
        g_term_input[g_term_input_len++] = key;
        g_term_input[g_term_input_len]   = '\0';
    }
}

/* ==========================================================================
 * APP 1: Files - NyxFS (Create Folder/File, Delete, Open in Pad, Run ELF)
 * ========================================================================== */

static int  g_files_selected = -1;
static int  g_files_seq      = 1;
static char g_files_msg[64]  = "";
static char g_files_cwd[NYXFS_MAX_PATH] = "/";
static int  g_files_list[NYXFS_MAX_NODES];
static int  g_files_list_count = 0;

void apps_open_files_dir(const char *dir_path) {
    if (!dir_path) return;
    char norm[NYXFS_MAX_PATH];
    if (nyxfs_resolve_path("/", dir_path, norm, sizeof(norm)) == 0 && nyxfs_is_dir(norm)) {
        a_copy(g_files_cwd, norm, sizeof(g_files_cwd));
        g_files_selected = -1;
    }
    wm_open_or_focus(1);
}

static void files_refresh_dir(void) {
    g_files_list_count = nyxfs_listdir(g_files_cwd, g_files_list, NYXFS_MAX_NODES);
    if (g_files_list_count < 0) {
        a_copy(g_files_cwd, "/", sizeof(g_files_cwd));
        g_files_list_count = nyxfs_listdir("/", g_files_list, NYXFS_MAX_NODES);
    }
}

static void files_ensure_selection(void) {
    files_refresh_dir();
    for (int i = 0; i < g_files_list_count; i++) {
        if (g_files_list[i] == g_files_selected) return;
    }
    g_files_selected = (g_files_list_count > 0) ? g_files_list[0] : -1;
}

static void files_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    files_ensure_selection();
    uint32_t acc_glow = og_accent_glow();
    uint32_t acc_soft = og_accent_soft();

    int pad = 14;
    /* Toolbar + hierarchical Up button */
    draw_btn(cx + pad, cy + pad, 52, 26, "Up", 0);
    draw_btn(cx + pad + 60, cy + pad, 86, 26, "New File", 0);
    draw_btn(cx + pad + 154, cy + pad, 96, 26, "New Folder", 0);
    draw_btn(cx + pad + 258, cy + pad, 68, 26, "Delete", 1);
    if (g_files_msg[0] != '\0') {
        gfx_text_clipped(cx + pad + 338, cy + pad + 5, cw - 360, g_files_msg, OG_OK_GREEN, &g_font_ui);
    }

    int top_y = cy + pad + 34;
    int body_h = ch - pad * 2 - 34;
    int left_w = 248;
    int right_x = cx + pad + left_w + 10;
    int right_w = cw - pad * 2 - left_w - 10;

    gfx_rounded_rect(cx + pad, top_y, left_w, body_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, top_y, left_w, body_h, 8, 0x24242E);
    gfx_rounded_rect(right_x, top_y, right_w, body_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(right_x, top_y, right_w, body_h, 8, 0x24242E);

    gfx_text_clipped(cx + pad + 12, top_y + 10, left_w - 24, g_files_cwd, acc_glow, &g_font_mono);
    gfx_rect_alpha(cx + pad + 8, top_y + 30, left_w - 16, 1, 0x24242E, 255);

    int row_y = top_y + 38;
    for (int li = 0; li < g_files_list_count; li++) {
        int i = g_files_list[li];
        const nyxfs_node_t *n = nyxfs_get_node((size_t)i);
        if (!n || n->type == NYXFS_FREE) continue;
        if (row_y + 22 > top_y + body_h - 8) break;

        int sel = (i == g_files_selected);
        if (sel) {
            gfx_rounded_rect(cx + pad + 8, row_y - 2, left_w - 16, 20, 5, acc_soft, 230);
            gfx_rounded_rect(cx + pad + 8, row_y + 1, 3, 14, 1, acc_glow, 255);
        }

        int is_elf = (n->type == NYXFS_FILE && is_elf_path(n->path));
        const char *badge = (n->type == NYXFS_DIR) ? "DIR" : (is_elf ? "ELF" : "FILE");
        uint32_t bcol = (n->type == NYXFS_DIR) ? 0x38BDF8 : (is_elf ? OG_OK_GREEN : acc_glow);

        /* Display basename inside current directory */
        const char *base = n->path;
        for (const char *q = n->path; *q; q++) if (*q == '/') base = q + 1;

        gfx_text(cx + pad + 16, row_y + 1, badge, bcol, &g_font_ui_bold);
        gfx_text_clipped(cx + pad + 54, row_y + 1, left_w - 66, base,
                         sel ? OG_TEXT : OG_TEXT_MUTED, &g_font_mono);
        row_y += 22;
    }

    if (g_files_selected < 0) {
        gfx_text(right_x + 16, top_y + 18, "(empty directory)", OG_TEXT_MUTED, &g_font_ui);
        return;
    }
    const nyxfs_node_t *sel = nyxfs_get_node((size_t)g_files_selected);
    if (!sel) return;

    gfx_text_clipped(right_x + 14, top_y + 10, right_w - 130, sel->path, acc_glow, &g_font_ui_bold);
    if (sel->type == NYXFS_DIR) {
        draw_btn(right_x + right_w - 114, top_y + 4, 102, 24, "Open Dir", 1);
    } else if (sel->type == NYXFS_FILE) {
        draw_btn(right_x + right_w - 114, top_y + 4, 102, 24,
                 is_elf_path(sel->path) ? "Run in Term" : "Open in Pad", 1);
    }
    gfx_rect_alpha(right_x + 8, top_y + 32, right_w - 16, 1, 0x24242E, 255);

    if (sel->type == NYXFS_DIR) {
        gfx_text(right_x + 16, top_y + 46, "Directory container node.", OG_TEXT_MUTED, &g_font_ui);
        return;
    }

    if (is_elf_path(sel->path)) {
        gfx_text(right_x + 16, top_y + 46, "Standalone ELF64 (libnyx C userland, isolated CR3)",
                 OG_OK_GREEN, &g_font_ui_bold);
        gfx_text(right_x + 16, top_y + 68, "Click 'Run in Term' to execute in Ring 3.",
                 OG_TEXT_MUTED, &g_font_ui);
        return;
    }

    char buf[768];
    int64_t len = nyxfs_read(sel->path, buf, sizeof(buf));
    if (len <= 0) {
        gfx_text(right_x + 16, top_y + 46, "(empty file - click Open in Pad to edit)", OG_TEXT_MUTED, &g_font_ui);
        return;
    }

    int px = right_x + 16;
    int py = top_y + 44;
    int max_x = right_x + right_w - 16;
    int cur_x = px;
    for (int64_t k = 0; k < len; k++) {
        if (buf[k] == '\n') {
            cur_x = px;
            py += g_font_mono.line_height;
            if (py + 12 > top_y + body_h - 10) break;
            continue;
        }
        char chs[2] = { buf[k], '\0' };
        int adv = gfx_text_measure(chs, &g_font_mono);
        if (cur_x + adv > max_x) {
            cur_x = px;
            py += g_font_mono.line_height;
            if (py + 12 > top_y + body_h - 10) break;
        }
        gfx_text(cur_x, py, chs, OG_TEXT, &g_font_mono);
        cur_x += adv;
    }
}

static void files_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    int pad = 14, left_w = 248, cw = w->w - 2;
    files_refresh_dir();

    /* Toolbar buttons */
    if (ry >= pad && ry < pad + 26) {
        if (rx >= pad && rx < pad + 52) {
            char up[NYXFS_MAX_PATH];
            if (nyxfs_resolve_path(g_files_cwd, "..", up, sizeof(up)) == 0) {
                a_copy(g_files_cwd, up, sizeof(g_files_cwd));
                g_files_selected = -1;
            }
            return;
        }
        char name[32], path[NYXFS_MAX_PATH];
        size_t p = 0; name[0] = '\0';
        if (rx >= pad + 60 && rx < pad + 146) {
            a_append(name, sizeof(name), &p, "note");
            a_append_dec(name, sizeof(name), &p, (uint64_t)g_files_seq++);
            a_append(name, sizeof(name), &p, ".txt");
            if (nyxfs_resolve_path(g_files_cwd, name, path, sizeof(path)) == 0 &&
                nyxfs_write(path, "New note.\n", 10) == 0) {
                if (ata_is_present() && !config_get()->live_mode) (void)nyxfs_sync();
                a_copy(g_files_msg, "Created file", sizeof(g_files_msg));
            }
            return;
        }
        if (rx >= pad + 154 && rx < pad + 250) {
            a_append(name, sizeof(name), &p, "dir");
            a_append_dec(name, sizeof(name), &p, (uint64_t)g_files_seq++);
            if (nyxfs_resolve_path(g_files_cwd, name, path, sizeof(path)) == 0 &&
                nyxfs_mkdir(path) == 0) {
                if (ata_is_present() && !config_get()->live_mode) (void)nyxfs_sync();
                a_copy(g_files_msg, "Created folder", sizeof(g_files_msg));
            }
            return;
        }
        if (rx >= pad + 258 && rx < pad + 326 && g_files_selected >= 0) {
            const nyxfs_node_t *sel = nyxfs_get_node((size_t)g_files_selected);
            if (sel && sel->type != NYXFS_FREE && !is_elf_path(sel->path)) {
                int rc = nyxfs_rm(sel->path, 0);
                if (rc == -2) a_copy(g_files_msg, "Dir not empty (use rm -r)", sizeof(g_files_msg));
                else if (rc == 0) {
                    if (ata_is_present() && !config_get()->live_mode) (void)nyxfs_sync();
                    g_files_selected = -1;
                    a_copy(g_files_msg, "Deleted node", sizeof(g_files_msg));
                }
            }
            return;
        }
    }

    int top_y = pad + 34;
    if (g_files_selected >= 0 && ry >= top_y + 4 && ry < top_y + 28 &&
        rx >= cw - pad - 114 && rx < cw - pad - 12) {
        const nyxfs_node_t *sel = nyxfs_get_node((size_t)g_files_selected);
        if (sel && sel->type == NYXFS_DIR) {
            a_copy(g_files_cwd, sel->path, sizeof(g_files_cwd));
            g_files_selected = -1;
            return;
        }
        if (sel && sel->type == NYXFS_FILE) {
            if (is_elf_path(sel->path)) {
                char cmd[128]; size_t p = 0; cmd[0] = '\0';
                a_append(cmd, sizeof(cmd), &p, "exec ");
                a_append(cmd, sizeof(cmd), &p, sel->path);
                apps_run_in_term(cmd);
            } else {
                apps_open_in_pad(sel->path);
            }
            return;
        }
    }

    if (rx < pad || rx > pad + left_w || ry < top_y + 36) return;
    int target = (ry - (top_y + 36)) / 22;
    if (target >= 0 && target < g_files_list_count) {
        int nid = g_files_list[target];
        const nyxfs_node_t *n = nyxfs_get_node((size_t)nid);
        /* Clicking already-selected folder enters it cleanly */
        if (nid == g_files_selected && n && n->type == NYXFS_DIR) {
            a_copy(g_files_cwd, n->path, sizeof(g_files_cwd));
            g_files_selected = -1;
        } else {
            g_files_selected = nid;
        }
        g_files_msg[0] = '\0';
    }
}

/* ==========================================================================
 * APP 2: Privacy & Tasks Monitor (with Kill Action + NET STATS + [DENY] Log)
 * ========================================================================== */

#define AUDIT_MAX_LINES 12
#define AUDIT_MAX_COLS  76

static char g_audit_lines[AUDIT_MAX_LINES][AUDIT_MAX_COLS + 1];
static int  g_audit_count   = 0;
static int  g_audit_cur_col = 0;

static void audit_clear(void) {
    for (int i = 0; i < AUDIT_MAX_LINES; i++) g_audit_lines[i][0] = '\0';
    g_audit_count   = 1;
    g_audit_cur_col = 0;
}

static void audit_capture_char(char c) {
    if (c == '\r') return;
    if (c == '\n') {
        if (g_audit_count < AUDIT_MAX_LINES) g_audit_count++;
        else {
            for (int i = 1; i < AUDIT_MAX_LINES; i++) a_copy(g_audit_lines[i - 1], g_audit_lines[i], AUDIT_MAX_COLS + 1);
        }
        g_audit_lines[g_audit_count - 1][0] = '\0';
        g_audit_cur_col = 0;
        return;
    }
    if (g_audit_cur_col < AUDIT_MAX_COLS && c >= 0x20 && c <= 0x7E) {
        g_audit_lines[g_audit_count - 1][g_audit_cur_col++] = c;
        g_audit_lines[g_audit_count - 1][g_audit_cur_col]   = '\0';
    }
}

static void monitor_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    uint32_t acc_glow = og_accent_glow();
    int pad = 14;

    gfx_text(cx + pad, cy + pad + 4, "ACTIVE TASKS & ISOLATED CR3 MATRIX", OG_TEXT_MUTED, &g_font_ui_bold);
    draw_btn(cx + cw - pad - 270, cy + pad - 2, 112, 26, "Test Prompt", 0);
    draw_btn(cx + cw - pad - 148, cy + pad - 2, 148, 26, "Run test-privacy", 1);

    int tbl_y = cy + pad + 32;
    int tbl_h = 156;
    gfx_rounded_rect(cx + pad, tbl_y, cw - pad * 2, tbl_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, tbl_y, cw - pad * 2, tbl_h, 8, 0x24242E);

    gfx_text(cx + pad + 14, tbl_y + 10, "PID  R   STATE     CR3         CAPS           NAME",
             acc_glow, &g_font_mono);
    gfx_rect_alpha(cx + pad + 8, tbl_y + 28, cw - pad * 2 - 16, 1, 0x24242E, 255);

    int ry = tbl_y + 36;
    char caps_buf[24];
    for (size_t i = 0; i < MAX_TASKS; i++) {
        const task_t *t = sched_get_task_slot(i);
        if (!t || t->state == TASK_UNUSED) continue;
        if (ry + 16 > tbl_y + tbl_h - 6) break;

        caps_format(t->caps, caps_buf, sizeof(caps_buf));
        gfx_text_dec(cx + pad + 14, ry + 1, t->id, OG_TEXT, &g_font_mono);
        gfx_text(cx + pad + 50, ry + 1, t->is_user ? "R3" : "R0",
                 t->is_user ? acc_glow : OG_TEXT_MUTED, &g_font_mono);
        gfx_text(cx + pad + 80, ry + 1, sched_state_name(t->state), OG_TEXT, &g_font_mono);
        char cr3s[11];
        static const char hex[] = "0123456789ABCDEF";
        cr3s[0] = '0'; cr3s[1] = 'x';
        for (int h = 0; h < 8; h++) cr3s[2 + h] = hex[(t->pml4_phys >> (28 - h * 4)) & 0xF];
        cr3s[10] = '\0';
        gfx_text(cx + pad + 148, ry + 1, cr3s, OG_TEXT_MUTED, &g_font_mono);
        gfx_text_clipped(cx + pad + 236, ry + 1, 108, caps_buf,
                         (t->caps & CAP_ADMIN) ? OG_OK_GREEN : OG_TEXT, &g_font_mono);
        gfx_text_clipped(cx + pad + 350, ry + 1, cw - pad * 2 - 420, t->name, OG_TEXT, &g_font_mono);

        /* Kill button for live non-PID0 tasks */
        if (t->id > 0 && t->state != TASK_DEAD) {
            draw_btn(cx + cw - pad - 58, ry - 1, 46, 17, "Kill", 1);
        }
        ry += 20;
    }

    int net_y = tbl_y + tbl_h + 10;
    int net_h = 34;
    gfx_rounded_rect(cx + pad, net_y, cw - pad * 2, net_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, net_y, cw - pad * 2, net_h, 8, 0x24242E);

    net_stats_t ns;
    net_get_stats(&ns);
    gfx_text(cx + pad + 14, net_y + 10, "NET STATS",
             net_is_up() ? OG_OK_GREEN : OG_TEXT_DIM, &g_font_ui_bold);

    int nx = cx + pad + 106;
    gfx_text(nx, net_y + 10, "ARP", OG_TEXT_MUTED, &g_font_mono);
    gfx_text_dec(nx + 28, net_y + 10, ns.arp_tx, OG_TEXT, &g_font_mono);
    gfx_text(nx + 48, net_y + 10, "/", OG_TEXT_DIM, &g_font_mono);
    gfx_text_dec(nx + 58, net_y + 10, ns.arp_rx, acc_glow, &g_font_mono);

    nx += 108;
    gfx_text(nx, net_y + 10, "ICMP", OG_TEXT_MUTED, &g_font_mono);
    gfx_text_dec(nx + 36, net_y + 10, ns.icmp_tx, OG_TEXT, &g_font_mono);
    gfx_text(nx + 56, net_y + 10, "/", OG_TEXT_DIM, &g_font_mono);
    gfx_text_dec(nx + 66, net_y + 10, ns.icmp_rx, acc_glow, &g_font_mono);

    nx += 116;
    gfx_text(nx, net_y + 10, "UDP", OG_TEXT_MUTED, &g_font_mono);
    gfx_text_dec(nx + 28, net_y + 10, ns.udp_tx, OG_TEXT, &g_font_mono);
    gfx_text(nx + 48, net_y + 10, "/", OG_TEXT_DIM, &g_font_mono);
    gfx_text_dec(nx + 58, net_y + 10, ns.udp_rx, acc_glow, &g_font_mono);

    nx += 108;
    gfx_text(nx, net_y + 10, "TCP", OG_TEXT_MUTED, &g_font_mono);
    gfx_text_dec(nx + 28, net_y + 10, ns.tcp_tx, OG_TEXT, &g_font_mono);
    gfx_text(nx + 48, net_y + 10, "/", OG_TEXT_DIM, &g_font_mono);
    gfx_text_dec(nx + 58, net_y + 10, ns.tcp_rx, acc_glow, &g_font_mono);

    int log_y = net_y + net_h + 10;
    int log_h = ch - (log_y - cy) - pad;
    gfx_rounded_rect(cx + pad, log_y, cw - pad * 2, log_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, log_y, cw - pad * 2, log_h, 8, 0x24242E);

    gfx_text(cx + pad + 14, log_y + 10, "CAPABILITY ENFORCEMENT LOG (FS + NET)",
             acc_glow, &g_font_ui_bold);
    gfx_rect_alpha(cx + pad + 8, log_y + 28, cw - pad * 2 - 16, 1, 0x24242E, 255);

    int ly = log_y + 36;
    if (g_audit_count <= 1 && g_audit_lines[0][0] == '\0') {
        gfx_text(cx + pad + 14, ly,
                 "Click 'Run test-privacy' to audit Ring 3 CAP_FS_READ & CAP_NET enforcement.",
                 OG_TEXT_MUTED, &g_font_ui);
        return;
    }

    for (int i = 0; i < g_audit_count && ly + 12 < log_y + log_h - 6; i++) {
        const char *l = g_audit_lines[i];
        uint32_t col = OG_TEXT;
        if (l[0] == ' ' && l[1] == ' ' && l[2] == '[' && l[3] == 'D') col = acc_glow;
        gfx_text_clipped(cx + pad + 14, ly, cw - pad * 2 - 28, l, col, &g_font_mono);
        ly += g_font_mono.line_height;
    }
}

static void monitor_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    int pad = 14, cw = w->w - 2;
    if (ry >= pad - 2 && ry < pad + 24) {
        if (rx >= cw - pad - 270 && rx < cw - pad - 158) {
            perm_trigger_demo();
            return;
        }
        if (rx >= cw - pad - 148 && rx < cw - pad) {
            audit_clear();
            fb_set_capture_hook(audit_capture_char);
            shell_execute("test-privacy");
            shell_execute("test-net-privacy");
            fb_set_capture_hook(0);
            return;
        }
    }

    /* Per-row Kill button */
    int tbl_y = pad + 32;
    int row_y = tbl_y + 36;
    for (size_t i = 0; i < MAX_TASKS; i++) {
        const task_t *t = sched_get_task_slot(i);
        if (!t || t->state == TASK_UNUSED) continue;
        if (row_y + 16 > tbl_y + 156 - 6) break;
        if (t->id > 0 && t->state != TASK_DEAD &&
            rx >= cw - pad - 58 && rx < cw - pad - 12 &&
            ry >= row_y - 1 && ry < row_y + 16) {
            (void)task_kill((int)t->id);
            return;
        }
        row_y += 20;
    }
}

/* ==========================================================================
 * APP 3: Nyx Web (Back, Reload, Go, auto-http://, CAP_NET badge)
 * ========================================================================== */

#define WEB_URL_MAX  128
#define WEB_BODY_MAX 2048
#define WEB_OUT_MAX  1024

static char   g_web_url[WEB_URL_MAX]      = "http://example.com";
static char   g_web_prev_url[WEB_URL_MAX] = "";
static size_t g_web_url_len               = 18;
static char   g_web_status[96]            = "Ready. Press Enter or click Go (CAP_NET required).";
static char   g_web_rendered[WEB_OUT_MAX];
static int    g_web_ok                    = 0;

static void web_normalize_url(void) {
    if (g_web_url[0] == '\0') return;
    if (!a_starts(g_web_url, "http://") && !a_starts(g_web_url, "https://")) {
        char tmp[WEB_URL_MAX];
        size_t p = 0; tmp[0] = '\0';
        a_append(tmp, sizeof(tmp), &p, "http://");
        a_append(tmp, sizeof(tmp), &p, g_web_url);
        a_copy(g_web_url, tmp, sizeof(g_web_url));
        g_web_url_len = a_strlen(g_web_url);
    }
}

static void html_to_text(const char *html, size_t in_len, char *out, size_t cap) {
    size_t i = 0, o = 0;
    int in_skip = 0, last_nl = 1;
    while (i < in_len && o + 2 < cap) {
        if (html[i] == '<') {
            if (ci_starts(html + i, "<script")) in_skip = 1;
            else if (ci_starts(html + i, "</script")) in_skip = 0;
            else if (ci_starts(html + i, "<style")) in_skip = 1;
            else if (ci_starts(html + i, "</style")) in_skip = 0;
            else if (!in_skip) {
                if (ci_starts(html + i, "<br") || ci_starts(html + i, "</p") ||
                    ci_starts(html + i, "</h1") || ci_starts(html + i, "</h2") ||
                    ci_starts(html + i, "</title") || ci_starts(html + i, "</div") ||
                    ci_starts(html + i, "<li")) {
                    if (!last_nl) { out[o++] = '\n'; last_nl = 1; }
                    if ((ci_starts(html + i, "</h1") || ci_starts(html + i, "</p")) && o + 1 < cap)
                        out[o++] = '\n';
                    if (ci_starts(html + i, "<li") && o + 2 < cap) {
                        out[o++] = '-'; out[o++] = ' '; last_nl = 0;
                    }
                } else if ((ci_starts(html + i, "<h1") || ci_starts(html + i, "<h2")) && o + 2 < cap) {
                    if (!last_nl) out[o++] = '\n';
                    out[o++] = '#'; out[o++] = ' '; last_nl = 0;
                }
            }
            while (i < in_len && html[i] != '>') i++;
            if (i < in_len) i++;
            continue;
        }
        if (in_skip) { i++; continue; }

        char c = html[i++];
        if (c == '&') {
            if (ci_starts(html + i - 1, "&amp;"))       { c = '&';  i += 4; }
            else if (ci_starts(html + i - 1, "&lt;"))   { c = '<';  i += 3; }
            else if (ci_starts(html + i - 1, "&gt;"))   { c = '>';  i += 3; }
            else if (ci_starts(html + i - 1, "&quot;")) { c = '"';  i += 5; }
            else if (ci_starts(html + i - 1, "&#39;"))  { c = '\''; i += 4; }
            else if (ci_starts(html + i - 1, "&nbsp;")) { c = ' ';  i += 5; }
        }
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        if (c == ' ' && (last_nl || (o > 0 && out[o - 1] == ' '))) continue;
        if (c < 0x20 || c > 0x7E) c = '.';
        out[o++] = c;
        last_nl = 0;
    }
    out[o] = '\0';
}

static void web_fetch(int save_history) {
    static char raw_body[WEB_BODY_MAX];
    http_response_t resp;

    web_normalize_url();
    if (ghost_mode_enabled()) {
        g_web_ok = 0;
        ghost_record_drop();
        a_copy(g_web_status, "Blocked by Ghost Mode (kill-switch active).", sizeof(g_web_status));
        g_web_rendered[0] = '\0';
        return;
    }
    if (!net_is_up()) {
        g_web_ok = 0;
        a_copy(g_web_status, "Network offline (no E1000 link).", sizeof(g_web_status));
        g_web_rendered[0] = '\0';
        return;
    }
    if (save_history && !a_streq(g_web_url, g_web_prev_url)) {
        a_copy(g_web_prev_url, g_web_url, sizeof(g_web_prev_url));
    }

    int rc = http_get(g_web_url, &resp, raw_body, sizeof(raw_body));
    if (rc == -2) { g_web_ok = 0; a_copy(g_web_status, "HTTPS/TLS not yet supported - use http:// URLs.", sizeof(g_web_status)); g_web_rendered[0] = '\0'; return; }
    if (rc == -3) { g_web_ok = 0; a_copy(g_web_status, "DNS resolution failed (10.0.2.3:53).", sizeof(g_web_status)); g_web_rendered[0] = '\0'; return; }
    if (rc == -4) { g_web_ok = 0; a_copy(g_web_status, "TCP connect failed (timeout/reset).", sizeof(g_web_status)); g_web_rendered[0] = '\0'; return; }
    if (rc != 0)  { g_web_ok = 0; a_copy(g_web_status, "HTTP request failed (CAP_NET or network error).", sizeof(g_web_status)); g_web_rendered[0] = '\0'; return; }

    g_web_ok = 1;
    size_t sp = 0;
    g_web_status[0] = '\0';
    a_append(g_web_status, sizeof(g_web_status), &sp, resp.status_line);
    a_append(g_web_status, sizeof(g_web_status), &sp, "  |  CAP_NET OK  |  ");
    a_append_dec(g_web_status, sizeof(g_web_status), &sp, (uint64_t)resp.body_len);
    a_append(g_web_status, sizeof(g_web_status), &sp, " B");
    html_to_text(raw_body, resp.body_len, g_web_rendered, sizeof(g_web_rendered));
}

static void web_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    uint32_t acc_glow = og_accent_glow();
    int pad = 14;

    draw_btn(cx + pad, cy + pad, 50, 28, "Back", 0);
    draw_btn(cx + pad + 56, cy + pad, 60, 28, "Reload", 0);

    int bar_x = cx + pad + 124;
    int bar_w = cw - pad * 2 - 124 - 66;
    gfx_rounded_rect(bar_x, cy + pad, bar_w, 28, 7, OG_SURFACE_DARK, 245);
    gfx_rounded_outline(bar_x, cy + pad, bar_w, 28, 7, OG_BORDER_LIGHT);
    gfx_text_clipped(bar_x + 12, cy + pad + 7, bar_w - 24, g_web_url, OG_TEXT, &g_font_mono);
    int cur_x = bar_x + 12 + gfx_text_measure(g_web_url, &g_font_mono) + 1;
    if (cur_x + 6 < bar_x + bar_w - 6) {
        gfx_rounded_rect(cur_x, cy + pad + 8, 2, 13, 1, acc_glow, 240);
    }

    draw_btn(cx + cw - pad - 58, cy + pad, 58, 28, "Go", 1);

    /* Status strip + CAP_NET badge */
    gfx_text_clipped(cx + pad + 4, cy + pad + 36, cw - pad * 2 - 90,
                     g_web_status, g_web_ok ? OG_OK_GREEN : OG_TEXT_MUTED, &g_font_ui);
    gfx_rounded_rect(cx + cw - pad - 76, cy + pad + 34, 76, 18, 5,
                     net_is_up() ? OG_GREEN_SOFT : OG_SURFACE_ELEVATED, 230);
    gfx_rounded_outline(cx + cw - pad - 76, cy + pad + 34, 76, 18, 5,
                        net_is_up() ? OG_OK_GREEN : OG_BORDER_SUBTLE);
    gfx_text(cx + cw - pad - 66, cy + pad + 36, "CAP_NET",
             net_is_up() ? OG_OK_GREEN : OG_TEXT_DIM, &g_font_ui_bold);

    int pane_y = cy + pad + 58;
    int pane_h = ch - pad * 2 - 58;
    gfx_rounded_rect(cx + pad, pane_y, cw - pad * 2, pane_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, pane_y, cw - pad * 2, pane_h, 8, 0x24242E);

    if (g_web_rendered[0] == '\0') {
        gfx_text(cx + pad + 18, pane_y + 20,
                 "Enter any URL (http:// auto-added) and click Go to fetch via Nyx TCP/IP.",
                 OG_TEXT_MUTED, &g_font_ui);
        return;
    }

    int px = cx + pad + 16, py = pane_y + 14;
    int max_x = cx + cw - pad - 16, cur = px, is_heading = 0;
    for (size_t i = 0; g_web_rendered[i] != '\0'; i++) {
        char c = g_web_rendered[i];
        if (cur == px && c == '#') is_heading = 1;
        if (c == '\n') {
            cur = px; is_heading = 0;
            py += g_font_ui.line_height;
            if (py + 14 > pane_y + pane_h - 10) break;
            continue;
        }
        char s[2] = { c, '\0' };
        const aa_font_t *f = is_heading ? &g_font_ui_bold : &g_font_ui;
        int adv = gfx_text_measure(s, f);
        if (cur + adv > max_x) {
            cur = px;
            py += f->line_height;
            if (py + 14 > pane_y + pane_h - 10) break;
        }
        gfx_text(cur, py, s, is_heading ? acc_glow : OG_TEXT, f);
        cur += adv;
    }
}

static void web_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    int pad = 14, cw = w->w - 2;
    if (ry < pad || ry >= pad + 28) return;
    if (rx >= pad && rx < pad + 50 && g_web_prev_url[0] != '\0') {
        a_copy(g_web_url, g_web_prev_url, sizeof(g_web_url));
        g_web_url_len = a_strlen(g_web_url);
        web_fetch(0);
    } else if (rx >= pad + 56 && rx < pad + 116) {
        web_fetch(0);
    } else if (rx >= cw - pad - 58 && rx < cw - pad) {
        web_fetch(1);
    }
}

static void web_key(win_t *w, char key) {
    (void)w;
    if (key == '\b') {
        if (g_web_url_len > 0) g_web_url[--g_web_url_len] = '\0';
        return;
    }
    if (key == '\n') { web_fetch(1); return; }
    if (key >= 0x20 && key <= 0x7E && g_web_url_len < WEB_URL_MAX - 1) {
        g_web_url[g_web_url_len++] = key;
        g_web_url[g_web_url_len]   = '\0';
    }
}

/* ==========================================================================
 * APP 4: Nyx Pad (New, Open, Save + Line/Byte Count)
 * ========================================================================== */

#define PAD_BUF_MAX 1024

static char   g_pad_path[NYXFS_MAX_PATH];
static char   g_pad_buf[PAD_BUF_MAX];
static size_t g_pad_len    = 0;
static int    g_pad_saved  = 0;
static int    g_pad_loaded = 0;
static int    g_pad_fidx   = 0;
static int    g_pad_newseq = 1;

static int pad_is_text_file(const nyxfs_node_t *n) {
    return (n && n->type == NYXFS_FILE && !is_elf_path(n->path));
}

static void pad_load_path(const char *path) {
    a_copy(g_pad_path, path, sizeof(g_pad_path));
    int64_t r = nyxfs_read(path, g_pad_buf, sizeof(g_pad_buf));
    if (r >= 0) g_pad_len = (size_t)r;
    else { g_pad_len = 0; g_pad_buf[0] = '\0'; }
    g_pad_saved  = 0;
    g_pad_loaded = 1;
}

void apps_open_in_pad(const char *path) {
    if (!path || path[0] == '\0') return;
    pad_load_path(path);
    wm_open_or_focus(4);
}

static void pad_cycle_file(void) {
    for (int step = 1; step <= NYXFS_MAX_NODES; step++) {
        int idx = (g_pad_fidx + step) % NYXFS_MAX_NODES;
        const nyxfs_node_t *n = nyxfs_get_node((size_t)idx);
        if (pad_is_text_file(n)) { g_pad_fidx = idx; pad_load_path(n->path); return; }
    }
}

static void pad_new_file(void) {
    char pth[NYXFS_MAX_PATH];
    size_t p = 0; pth[0] = '\0';
    a_append(pth, sizeof(pth), &p, "/home/user/scratch");
    a_append_dec(pth, sizeof(pth), &p, (uint64_t)g_pad_newseq++);
    a_append(pth, sizeof(pth), &p, ".txt");
    a_copy(g_pad_path, pth, sizeof(g_pad_path));
    g_pad_buf[0] = '\0';
    g_pad_len = 0;
    g_pad_saved = 0;
    g_pad_loaded = 1;
}

static void pad_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    if (!g_pad_loaded) pad_load_path("/home/user/readme.txt");
    uint32_t acc_glow = og_accent_glow();

    int pad = 14;
    gfx_text_clipped(cx + pad, cy + pad + 4, cw - 246, g_pad_path, acc_glow, &g_font_ui_bold);

    draw_btn(cx + cw - pad - 206, cy + pad - 2, 58, 26, "New", 0);
    draw_btn(cx + cw - pad - 140, cy + pad - 2, 66, 26, "Open", 0);
    draw_btn(cx + cw - pad - 66,  cy + pad - 2, 66, 26, "Save", 1);

    int ed_y = cy + pad + 32;
    int ed_h = ch - pad * 2 - 58;
    gfx_rounded_rect(cx + pad, ed_y, cw - pad * 2, ed_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, ed_y, cw - pad * 2, ed_h, 8, 0x24242E);

    int px = cx + pad + 14, py = ed_y + 12;
    int max_x = cx + cw - pad - 14, cur_x = px;
    uint64_t lines = 1;

    for (size_t i = 0; i < g_pad_len; i++) {
        char c = g_pad_buf[i];
        if (c == '\n') { lines++; cur_x = px; py += g_font_mono.line_height; continue; }
        char chs[2] = { c, '\0' };
        int adv = gfx_text_measure(chs, &g_font_mono);
        if (cur_x + adv > max_x) { cur_x = px; py += g_font_mono.line_height; }
        if (py + 12 < ed_y + ed_h - 8) gfx_text(cur_x, py, chs, OG_TEXT, &g_font_mono);
        cur_x += adv;
    }

    if (py + 12 < ed_y + ed_h - 8) gfx_rounded_rect(cur_x + 1, py + 1, 6, 13, 2, acc_glow, 230);

    int fy = cy + ch - pad - 16;
    char stat[64];
    size_t sp = 0; stat[0] = '\0';
    a_append_dec(stat, sizeof(stat), &sp, lines);
    a_append(stat, sizeof(stat), &sp, " lines  |  ");
    a_append_dec(stat, sizeof(stat), &sp, (uint64_t)g_pad_len);
    a_append(stat, sizeof(stat), &sp, " bytes");
    gfx_text(cx + pad, fy, stat, OG_TEXT_MUTED, &g_font_ui);

    if (g_pad_saved == 1) gfx_text(cx + cw - pad - 134, fy, "Saved to ATA disk", OG_OK_GREEN, &g_font_ui_bold);
    else if (g_pad_saved == 2) gfx_text(cx + cw - pad - 134, fy, "Saved (RAM only)", OG_TEXT_MUTED, &g_font_ui);
}

static void pad_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    int cw = w->w - 2, pad = 14;
    if (ry >= pad - 2 && ry < pad + 24) {
        if (rx >= cw - pad - 206 && rx < cw - pad - 148) pad_new_file();
        else if (rx >= cw - pad - 140 && rx < cw - pad - 74) pad_cycle_file();
        else if (rx >= cw - pad - 66 && rx < cw - pad) {
            if (nyxfs_write(g_pad_path, g_pad_buf, g_pad_len) == 0) {
                g_pad_saved = (ata_is_present() && !config_get()->live_mode && nyxfs_sync() == 0) ? 1 : 2;
            }
        }
    }
}

static void pad_key(win_t *w, char key) {
    (void)w;
    g_pad_saved = 0;
    if (key == '\b') {
        if (g_pad_len > 0) g_pad_buf[--g_pad_len] = '\0';
        return;
    }
    if ((key == '\n' || (key >= 0x20 && key <= 0x7E)) && g_pad_len < PAD_BUF_MAX - 1) {
        g_pad_buf[g_pad_len++] = key;
        g_pad_buf[g_pad_len]   = '\0';
    }
}

/* ==========================================================================
 * APP 5: Nyx Calc
 * ========================================================================== */

static int64_t g_calc_acc = 0, g_calc_cur = 0;
static char    g_calc_op  = 0;
static int     g_calc_new = 1, g_calc_err = 0;

static void calc_press_label(const char *lbl) {
    char c = lbl[0];
    if (c == 'C') { g_calc_acc = g_calc_cur = 0; g_calc_op = 0; g_calc_new = 1; g_calc_err = 0; return; }
    if (c == 'B') { if (!g_calc_err) g_calc_cur /= 10; return; }
    if (c >= '0' && c <= '9') {
        if (g_calc_err) { g_calc_err = 0; g_calc_cur = 0; }
        g_calc_cur = g_calc_new ? (c - '0') : (g_calc_cur * 10 + (c - '0'));
        g_calc_new = 0;
        return;
    }
    if (g_calc_op != 0 && !g_calc_new) {
        if (g_calc_op == '+') g_calc_acc += g_calc_cur;
        else if (g_calc_op == '-') g_calc_acc -= g_calc_cur;
        else if (g_calc_op == '*') g_calc_acc *= g_calc_cur;
        else if (g_calc_op == '/') {
            if (g_calc_cur == 0) { g_calc_err = 1; g_calc_op = 0; g_calc_new = 1; return; }
            g_calc_acc /= g_calc_cur;
        }
        g_calc_cur = g_calc_acc;
    } else if (g_calc_op == 0) {
        g_calc_acc = g_calc_cur;
    }
    g_calc_op = (c == '=') ? 0 : c;
    g_calc_new = 1;
}

static void calc_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w; (void)ch;
    uint32_t acc = og_accent(), acc_glow = og_accent_glow(), acc_soft = og_accent_soft();
    int pad = 14;

    gfx_rounded_rect(cx + pad, cy + pad, cw - pad * 2, 58, 10, OG_SURFACE_DARK, 245);
    gfx_rounded_outline(cx + pad, cy + pad, cw - pad * 2, 58, 10, 0x24242E);
    if (g_calc_op != 0) {
        char op_s[2] = { g_calc_op, '\0' };
        gfx_text(cx + pad + 12, cy + pad + 8, op_s, acc_glow, &g_font_ui_bold);
    }

    if (g_calc_err) {
        int ew = gfx_text_measure("ERR", &g_font_display);
        gfx_text(cx + cw - pad - 14 - ew, cy + pad + 18, "ERR", acc_glow, &g_font_display);
    } else {
        int64_t val = g_calc_cur;
        int neg = (val < 0);
        uint64_t mag = neg ? (uint64_t)(-(val + 1)) + 1ULL : (uint64_t)val;
        char buf[24]; int len = 0;
        if (mag == 0) buf[len++] = '0';
        else {
            char rev[24]; int r = 0;
            while (mag > 0) { rev[r++] = (char)('0' + (mag % 10)); mag /= 10; }
            if (neg) buf[len++] = '-';
            while (r > 0) buf[len++] = rev[--r];
        }
        buf[len] = '\0';
        int tw = gfx_text_measure(buf, &g_font_display);
        gfx_text(cx + cw - pad - 14 - tw, cy + pad + 18, buf, OG_TEXT, &g_font_display);
    }

    static const char *const keys[4][4] = {
        { "7", "8", "9", "/" },
        { "4", "5", "6", "*" },
        { "1", "2", "3", "-" },
        { "C", "0", "=", "+" },
    };

    int bw = (cw - pad * 2 - 24) / 4, bh = 44, gy = cy + pad + 70;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            int bx = cx + pad + c * (bw + 8), by = gy + r * (bh + 8);
            const char *lbl = keys[r][c];
            int is_accent = (c == 3 || lbl[0] == '=');
            int is_clear  = (lbl[0] == 'C');
            gfx_rounded_rect(bx, by, bw, bh, 9, is_accent ? acc_soft : OG_SURFACE_ELEVATED, 240);
            gfx_rounded_outline(bx, by, bw, bh, 9, is_accent ? acc : OG_BORDER_SUBTLE);
            int lw = gfx_text_measure(lbl, &g_font_ui_bold);
            gfx_text(bx + (bw - lw) / 2, by + 14, lbl, is_clear ? acc_glow : OG_TEXT, &g_font_ui_bold);
        }
    }

    int bs_y = gy + 4 * (bh + 8);
    draw_btn(cx + pad, bs_y, cw - pad * 2, 32, "BACKSPACE", 0);
}

static void calc_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    static const char *const keys[4][4] = {
        { "7", "8", "9", "/" },
        { "4", "5", "6", "*" },
        { "1", "2", "3", "-" },
        { "C", "0", "=", "+" },
    };
    int cw = w->w - 2, pad = 14, bw = (cw - pad * 2 - 24) / 4, bh = 44, gy = pad + 70;
    if (ry >= gy && ry < gy + 4 * (bh + 8)) {
        int r = (ry - gy) / (bh + 8), c = (rx - pad) / (bw + 8);
        if (rx >= pad && r >= 0 && r < 4 && c >= 0 && c < 4) calc_press_label(keys[r][c]);
        return;
    }
    if (ry >= gy + 4 * (bh + 8) && ry < gy + 4 * (bh + 8) + 32 && rx >= pad && rx < cw - pad) {
        calc_press_label("B");
    }
}

/* ==========================================================================
 * APP 6: Unified Settings Hub (2-Column, 7 Sidebar Tabs, Save All Bar)
 * ========================================================================== */

static int g_set_tab      = 0; /* 0..6 */
static int g_set_field    = 0; /* Account tab: 0=username, 1=pin */
static int g_set_saved    = 0; /* 0=none, 1=ATA, 2=RAM, 3=backup */

static int run_config_backup(void) {
    char b1[512], b2[256];
    int ok = 1;
    (void)nyxfs_create("/etc/backup", NYXFS_DIR);
    int64_t n1 = nyxfs_read("/etc/nyx.conf", b1, sizeof(b1));
    if (n1 >= 0) ok &= (nyxfs_write("/etc/backup/nyx.conf.bak", b1, (size_t)n1) == 0);
    int64_t n2 = nyxfs_read("/etc/user.conf", b2, sizeof(b2));
    if (n2 >= 0) ok &= (nyxfs_write("/etc/backup/user.conf.bak", b2, (size_t)n2) == 0);
    if (ata_is_present() && !config_get()->live_mode && ok) {
        return (nyxfs_sync() == 0) ? 1 : 2;
    }
    return ok ? 2 : -1;
}

static void settings_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    nyx_config_t *cfg = config_get();
    uint32_t acc = og_accent();
    uint32_t acc_glow = og_accent_glow();
    uint32_t acc_soft = og_accent_soft();

    int pad = 12;
    int side_w = 176;
    int footer_h = 46;
    int body_h = ch - pad * 2 - footer_h - 6;

    /* Left frosted sidebar */
    gfx_rounded_rect(cx + pad, cy + pad, side_w, body_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, cy + pad, side_w, body_h, 8, 0x24242E);

    static const char *const tabs[7] = {
        "System & Display",
        "Account & Lock",
        "Privacy & Caps",
        "Network",
        "Sound",
        "Storage & Recovery",
        "About"
    };
    for (int i = 0; i < 7; i++) {
        int ty = cy + pad + 10 + i * 38;
        int sel = (g_set_tab == i);
        if (sel) {
            gfx_rounded_rect(cx + pad + 8, ty, side_w - 16, 32, 6, acc_soft, 230);
            gfx_rounded_rect(cx + pad + 8, ty + 6, 3, 20, 1, acc_glow, 255);
        }
        gfx_text(cx + pad + 20, ty + 9, tabs[i], sel ? OG_TEXT : OG_TEXT_MUTED,
                 sel ? &g_font_ui_bold : &g_font_ui);
    }

    /* Right detail pane */
    int rx = cx + pad + side_w + 10;
    int rw = cw - pad * 2 - side_w - 10;
    gfx_rounded_rect(rx, cy + pad, rw, body_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(rx, cy + pad, rw, body_h, 8, 0x24242E);

    int px = rx + 20;
    int py = cy + pad + 16;

    if (g_set_tab == 0) {
        gfx_text(px, py, "SYSTEM & DISPLAY", acc_glow, &g_font_ui_bold);
        gfx_text(px, py + 24, "Resolution: 1280 x 800 @ 32bpp AA  |  Obsidian Glass 2.5", OG_TEXT_MUTED, &g_font_ui);
        gfx_text(px, py + 52, "ACCENT THEME", acc_glow, &g_font_ui_bold);
        static const char *const tn[3] = { "Crimson", "Ice Cyan", "Emerald" };
        static const uint32_t tc[3] = { 0xDC143C, 0x38BDF8, 0x34D399 };
        int bw = (rw - 40 - 20) / 3;
        for (int i = 0; i < 3; i++) {
            int bx = px + i * (bw + 10), by = py + 74;
            int act = ((int)gfx_get_theme() == i);
            gfx_rounded_rect(bx, by, bw, 34, 8, act ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 240);
            gfx_rounded_outline(bx, by, bw, 34, 8, act ? tc[i] : OG_BORDER_SUBTLE);
            gfx_circle_aa(bx + 16, by + 17, 5, tc[i], 255);
            gfx_text(bx + 28, by + 10, tn[i], act ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui_bold);
        }

        gfx_text(px, py + 130, "WALLPAPER", acc_glow, &g_font_ui_bold);
        int ww = (rw - 40 - 12) / 2;
        for (int i = 0; i < 4; i++) {
            int bx = px + (i % 2) * (ww + 12);
            int by = py + 154 + (i / 2) * 44;
            int sel = ((int)gfx_get_wallpaper() == i);
            gfx_rounded_rect(bx, by, ww, 36, 8, sel ? acc_soft : OG_SURFACE_ELEVATED, 240);
            gfx_rounded_outline(bx, by, ww, 36, 8, sel ? acc : OG_BORDER_SUBTLE);
            gfx_circle_aa(bx + 16, by + 18, 4, sel ? acc_glow : OG_TEXT_DIM, 255);
            gfx_text(bx + 28, by + 10, gfx_wallpaper_label((og_wallpaper_t)i),
                     sel ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui_bold);
        }
    } else if (g_set_tab == 1) {
        gfx_text(px, py, "ACCOUNT & LOCAL LOCK", acc_glow, &g_font_ui_bold);
        gfx_text(px, py + 24, "Offline local profile stored in /etc/user.conf (no cloud).", OG_TEXT_MUTED, &g_font_ui);

        gfx_text(px, py + 58, "USERNAME (click & type)", acc_glow, &g_font_ui_bold);
        gfx_rounded_rect(px, py + 80, rw - 40, 34, 7, OG_SURFACE_ELEVATED, 245);
        gfx_rounded_outline(px, py + 80, rw - 40, 34, 7, (g_set_field == 0) ? acc : OG_BORDER_SUBTLE);
        gfx_text(px + 12, py + 89, cfg->username, OG_TEXT, &g_font_mono);

        gfx_text(px, py + 132, "LOCAL PIN / PASSPHRASE (empty disables Lock)", acc_glow, &g_font_ui_bold);
        gfx_rounded_rect(px, py + 154, rw - 40, 34, 7, OG_SURFACE_ELEVATED, 245);
        gfx_rounded_outline(px, py + 154, rw - 40, 34, 7, (g_set_field == 1) ? acc : OG_BORDER_SUBTLE);
        char stars[NYX_PIN_MAX];
        size_t pl = a_strlen(cfg->pin);
        for (size_t i = 0; i < pl; i++) stars[i] = '*';
        stars[pl] = '\0';
        gfx_text(px + 12, py + 163, (pl > 0) ? stars : "(no PIN set)", (pl > 0) ? OG_TEXT : OG_TEXT_DIM, &g_font_mono);

        draw_btn(px, py + 210, 128, 30, "Lock Now", config_has_pin() ? 1 : 0);
        gfx_text(px + 142, py + 218, config_has_pin() ? "PIN active & ready" : "Set a PIN above first",
                 config_has_pin() ? OG_OK_GREEN : OG_TEXT_DIM, &g_font_ui);
    } else if (g_set_tab == 2) {
        gfx_text(px, py, "PRIVACY & CAPABILITIES", acc_glow, &g_font_ui_bold);
        gfx_text(px, py + 24, "Zero ambient authority. All Ring 3 syscalls are checked.", OG_TEXT_MUTED, &g_font_ui);

        gfx_rounded_rect(px, py + 54, rw - 40, 34, 7, OG_GREEN_SOFT, 230);
        gfx_rounded_outline(px, py + 54, rw - 40, 34, 7, OG_OK_GREEN);
        gfx_text(px + 14, py + 63, "telemetry=disabled (hardcoded - cannot be enabled)", OG_OK_GREEN, &g_font_ui_bold);

        gfx_text(px, py + 106, "DEFAULT PROFILE", acc_glow, &g_font_ui_bold);
        static const char *const pnames[3] = { "Strict (CAP_NONE)", "Balanced (CAP_FS_READ)", "Developer (CON|CLK|FSR)" };
        for (int i = 0; i < 3; i++) {
            int by = py + 128 + i * 38;
            int sel = ((int)cfg->profile == i);
            gfx_rounded_rect(px, by, rw - 40, 32, 7, sel ? acc_soft : OG_SURFACE_ELEVATED, 240);
            gfx_rounded_outline(px, by, rw - 40, 32, 7, sel ? acc : OG_BORDER_SUBTLE);
            gfx_circle_aa(px + 16, by + 16, 4, sel ? acc_glow : OG_TEXT_DIM, 255);
            gfx_text(px + 28, by + 9, pnames[i], sel ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui_bold);
        }
        draw_btn(px, py + 252, 184, 28, "Open Privacy & Tasks", 0);
    } else if (g_set_tab == 3) {
        gfx_text(px, py, "NETWORK (INTEL E1000)", acc_glow, &g_font_ui_bold);
        gfx_text(px, py + 26, net_is_up() ? "Link Status : ONLINE (10.0.2.15 / gw 10.0.2.2)"
                                          : "Link Status : OFFLINE",
                 net_is_up() ? OG_OK_GREEN : OG_TEXT_MUTED, &g_font_ui_bold);
        gfx_text(px, py + 48, "DNS Server  : 10.0.2.3:53 (QEMU SLIRP)", OG_TEXT_MUTED, &g_font_ui);
        gfx_text(px, py + 70, "Boot Traffic: ZERO outbound calls on boot", OG_OK_GREEN, &g_font_ui);

        gfx_rounded_rect(px, py + 104, rw - 40, 44, 8, OG_SURFACE_ELEVATED, 240);
        gfx_rounded_outline(px, py + 104, rw - 40, 44, 8, 0x24242E);
        gfx_text(px + 14, py + 118, "CAP_NET Gate", OG_TEXT, &g_font_ui_bold);
        draw_btn(px + rw - 40 - 116, py + 113, 102, 26,
                 cfg->net_gate_enabled ? "Gate: ON" : "Gate: OFF", cfg->net_gate_enabled);

        draw_btn(px, py + 168, 128, 30, "Test Ping", 1);
        draw_btn(px + 142, py + 168, 128, 30, "Test DNS", 0);
    } else if (g_set_tab == 4) {
        gfx_text(px, py, "SOUND & AUDIO", acc_glow, &g_font_ui_bold);
        gfx_text(px, py + 24, audio_get_controller_name(), OG_TEXT_MUTED, &g_font_ui);

        gfx_rounded_rect(px, py + 60, rw - 40, 56, 8, OG_SURFACE_ELEVATED, 240);
        gfx_rounded_outline(px, py + 60, rw - 40, 56, 8, 0x24242E);
        gfx_text(px + 16, py + 80, "System Audio", OG_TEXT, &g_font_ui_bold);

        int tgl_x = rx + rw - 20 - 204;
        gfx_rounded_rect(tgl_x, py + 74, 88, 28, 6,
                         audio_is_enabled() ? OG_GREEN_SOFT : OG_SURFACE_DARK, 240);
        gfx_rounded_outline(tgl_x, py + 74, 88, 28, 6,
                            audio_is_enabled() ? OG_OK_GREEN : OG_BORDER_SUBTLE);
        gfx_text(tgl_x + 16, py + 80, audio_is_enabled() ? "Sound ON" : "Muted",
                 audio_is_enabled() ? OG_OK_GREEN : OG_TEXT_MUTED, &g_font_ui_bold);

        /* Generous 20 px gap before Test Sound */
        int snd_x = rx + rw - 20 - 96;
        draw_btn(snd_x, py + 74, 88, 28, "Test Sound", 1);
    } else if (g_set_tab == 5) {
        int used = 0;
        for (int i = 0; i < NYXFS_MAX_NODES; i++) {
            const nyxfs_node_t *n = nyxfs_get_node((size_t)i);
            if (n && n->type != NYXFS_FREE) used++;
        }
        gfx_text(px, py, "STORAGE & RECOVERY", acc_glow, &g_font_ui_bold);
        gfx_text(px, py + 26, ata_is_present() ? "Disk Mode: Persistent ATA (NYXFS001)"
                                               : "Disk Mode: Live Ramdisk (ISO-only)",
                 ata_is_present() ? OG_OK_GREEN : acc_glow, &g_font_ui_bold);
        gfx_text(px, py + 50, "NyxFS Nodes Used:", OG_TEXT_MUTED, &g_font_ui);
        gfx_text_dec(px + 132, py + 50, (uint64_t)used, OG_TEXT, &g_font_ui_bold);
        gfx_text(px + 156, py + 50, "/ 64", OG_TEXT_DIM, &g_font_ui);

        draw_btn(px, py + 94, 152, 32, "Backup Config", 1);
        draw_btn(px + 166, py + 94, 168, 32, "Open Nyx Backup", 0);
        draw_btn(px, py + 142, 224, 32, "Reset / Re-run OOBE Setup", 0);
    } else {
        gfx_text(px, py, "ABOUT NYX OS v3.2", acc_glow, &g_font_ui_bold);
        gfx_text(px, py + 28, "CrixxLabs / nyx v3.2  -  Obsidian Glass 2.5", OG_TEXT, &g_font_ui_bold);
        gfx_text(px, py + 50, "Build: -std=gnu11 -O2 -Wall -Wextra -Werror (0 warnings)", OG_TEXT_MUTED, &g_font_mono);
        uint64_t k_kib = ((uint64_t)(__kernel_end - __kernel_start) + 1023) / 1024;
        gfx_text(px, py + 76, "Kernel:", OG_TEXT_MUTED, &g_font_ui);
        gfx_text_dec(px + 60, py + 76, k_kib, OG_TEXT, &g_font_ui_bold);
        gfx_text(px + 94, py + 76, "KiB  |  CPU:", OG_TEXT_MUTED, &g_font_ui);
        gfx_text_clipped(px + 172, py + 76, rw - 200, hw_probe_get_info()->brand, OG_TEXT, &g_font_ui);
        gfx_text(px, py + 102, "RAM:", OG_TEXT_MUTED, &g_font_ui);
        gfx_text_dec(px + 42, py + 102, pmm_get_used_bytes() / (1024 * 1024), acc_glow, &g_font_ui_bold);
        gfx_text(px + 64, py + 102, "/", OG_TEXT_DIM, &g_font_ui);
        gfx_text_dec(px + 76, py + 102, pmm_get_total_bytes() / (1024 * 1024), OG_TEXT_MUTED, &g_font_ui);
        gfx_text(px + 108, py + 102, "MB   |   Heap:", OG_TEXT_MUTED, &g_font_ui);
        gfx_text_dec(px + 198, py + 102, heap_get_used_bytes() / 1024, acc_glow, &g_font_ui_bold);
        gfx_text(px + 224, py + 102, "/ 512 KB", OG_TEXT_DIM, &g_font_ui);
        gfx_text(px, py + 136, "Author: Arjun Ramesh (CrixxLabs)  -  MIT License", OG_TEXT_MUTED, &g_font_ui);
    }

    /* Persistent bottom Save All Settings bar */
    int fy = cy + ch - footer_h;
    gfx_rect_alpha(cx + pad, fy - 4, cw - pad * 2, 1, OG_BORDER_SUBTLE, 200);
    draw_btn(cx + pad, fy + 4, 152, 30, "Save All Settings", 1);
    if (g_set_saved == 1)      gfx_text(cx + pad + 168, fy + 11, "Saved /etc/nyx.conf to ATA disk", OG_OK_GREEN, &g_font_ui_bold);
    else if (g_set_saved == 2) gfx_text(cx + pad + 168, fy + 11, "Saved /etc/nyx.conf (RAM only)", OG_TEXT_MUTED, &g_font_ui);
    else if (g_set_saved == 3) gfx_text(cx + pad + 168, fy + 11, "Config snapshot saved to /etc/backup/", OG_OK_GREEN, &g_font_ui_bold);
}

static void settings_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    nyx_config_t *cfg = config_get();
    int cw = w->w - 2, ch = w->h - 35;
    int pad = 12, side_w = 176, footer_h = 46;

    /* Footer Save All */
    int fy = ch - footer_h;
    if (ry >= fy + 4 && ry < fy + 34 && rx >= pad && rx < pad + 152) {
        int rc = config_save(1);
        g_set_saved = (rc == 1) ? 1 : 2;
        return;
    }

    /* Sidebar tabs */
    if (rx >= pad && rx < pad + side_w) {
        for (int i = 0; i < 7; i++) {
            int ty = pad + 10 + i * 38;
            if (ry >= ty && ry < ty + 32) { g_set_tab = i; g_set_saved = 0; return; }
        }
        return;
    }

    int px = pad + side_w + 10 + 20;
    int rw = cw - pad * 2 - side_w - 10;
    int py = pad + 16;

    if (g_set_tab == 0) {
        int bw = (rw - 40 - 20) / 3;
        if (ry >= py + 74 && ry < py + 108) {
            for (int i = 0; i < 3; i++) {
                int bx = px + i * (bw + 10);
                if (rx >= bx && rx < bx + bw) { gfx_set_theme((og_theme_t)i); cfg->theme = (og_theme_t)i; g_set_saved = 0; return; }
            }
        }
        int ww = (rw - 40 - 12) / 2;
        for (int i = 0; i < 4; i++) {
            int bx = px + (i % 2) * (ww + 12), by = py + 154 + (i / 2) * 44;
            if (rx >= bx && rx < bx + ww && ry >= by && ry < by + 36) {
                gfx_set_wallpaper((og_wallpaper_t)i); cfg->wallpaper = (og_wallpaper_t)i; g_set_saved = 0; return;
            }
        }
    } else if (g_set_tab == 1) {
        if (rx >= px && rx < px + rw - 40) {
            if (ry >= py + 80 && ry < py + 114) g_set_field = 0;
            else if (ry >= py + 154 && ry < py + 188) g_set_field = 1;
        }
        if (ry >= py + 210 && ry < py + 240 && rx >= px && rx < px + 128 && config_has_pin()) {
            wm_lock_screen();
        }
    } else if (g_set_tab == 2) {
        for (int i = 0; i < 3; i++) {
            int by = py + 128 + i * 38;
            if (rx >= px && rx < px + rw - 40 && ry >= by && ry < by + 32) {
                cfg->profile = (nyx_privacy_profile_t)i; g_set_saved = 0; return;
            }
        }
        if (rx >= px && rx < px + 184 && ry >= py + 252 && ry < py + 280) {
            wm_open_or_focus(2); /* Privacy & Tasks */
        }
    } else if (g_set_tab == 3) {
        if (ry >= py + 113 && ry < py + 139 && rx >= px + rw - 40 - 116 && rx < px + rw - 40 - 14) {
            cfg->net_gate_enabled = !cfg->net_gate_enabled; g_set_saved = 0;
        } else if (ry >= py + 168 && ry < py + 198) {
            if (rx >= px && rx < px + 128) apps_run_in_term("ping 10.0.2.2");
            else if (rx >= px + 142 && rx < px + 270) apps_run_in_term("dns example.com");
        }
    } else if (g_set_tab == 4) {
        int r_edge = pad + side_w + 10 + rw;
        if (ry >= py + 74 && ry < py + 102) {
            if (rx >= r_edge - 20 - 204 && rx < r_edge - 20 - 116) {
                audio_set_enabled(!audio_is_enabled()); cfg->sound_enabled = audio_is_enabled(); g_set_saved = 0;
            } else if (rx >= r_edge - 20 - 96 && rx < r_edge - 20 - 8) {
                audio_startup_chord();
            }
        }
    } else if (g_set_tab == 5) {
        if (ry >= py + 94 && ry < py + 126) {
            if (rx >= px && rx < px + 152) {
                (void)run_config_backup();
                g_set_saved = 3;
            } else if (rx >= px + 166 && rx < px + 334) {
                wm_open_or_focus(14); /* Nyx Backup */
            }
        } else if (ry >= py + 142 && ry < py + 174 && rx >= px && rx < px + 224) {
            wm_open_setup();
        }
    }
}

static void settings_key(win_t *w, char key) {
    (void)w;
    if (g_set_tab != 1) return;
    nyx_config_t *cfg = config_get();
    if (key == '\t') { g_set_field = !g_set_field; return; }
    char *dst = (g_set_field == 0) ? cfg->username : cfg->pin;
    size_t max = (g_set_field == 0) ? (NYX_USER_MAX - 1) : (NYX_PIN_MAX - 1);
    size_t len = a_strlen(dst);
    if (key == '\b') { if (len > 0) dst[len - 1] = '\0'; g_set_saved = 0; }
    else if (key >= 0x20 && key <= 0x7E && len < max) { dst[len] = key; dst[len + 1] = '\0'; g_set_saved = 0; }
}

/* ==========================================================================
 * APP 7: About Nyx v3.2
 * ========================================================================== */

static void about_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w; (void)ch;
    uint32_t acc_glow = og_accent_glow();
    const hw_info_t *hw = hw_probe_get_info();
    int pad = 22;

    gfx_text(cx + pad, cy + pad, "NYX", acc_glow, &g_font_display);
    gfx_text(cx + pad + 66, cy + pad + 2, "CrixxLabs / nyx v4.0", OG_TEXT, &g_font_ui_bold);
    gfx_text(cx + pad + 66, cy + pad + 18, "Liquid Glass + Spotlight + NyxFS v2 + Crypto", OG_TEXT_MUTED, &g_font_ui);
    gfx_rect_alpha(cx + pad, cy + pad + 42, cw - pad * 2, 1, OG_BORDER_SUBTLE, 200);

    uint64_t k_kib = ((uint64_t)(__kernel_end - __kernel_start) + 1023) / 1024;
    int sy = cy + pad + 56, vx = cx + pad + 120;

    gfx_text(cx + pad, sy, "Processor", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_clipped(vx, sy, cw - pad - vx + cx, hw->brand, OG_TEXT, &g_font_ui_bold);

    sy += 20;
    gfx_text(cx + pad, sy, "Kernel Image", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_dec(vx, sy, k_kib, OG_TEXT, &g_font_ui_bold);
    gfx_text(vx + 38, sy, "KiB (x86_64, Ring 0 + CR3-isolated Ring 3)", OG_TEXT_MUTED, &g_font_ui);

    sy += 20;
    gfx_text(cx + pad, sy, "Storage Mode", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(vx, sy, ata_is_present() ? "Persistent ATA (NYXFS001)" : "Live Ramdisk (ISO-only)",
             ata_is_present() ? OG_OK_GREEN : acc_glow, &g_font_ui_bold);

    sy += 20;
    gfx_text(cx + pad, sy, "Network", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(vx, sy, net_is_up() ? "Intel E1000 (10.0.2.15, CAP_NET)" : "Offline",
             net_is_up() ? OG_OK_GREEN : OG_TEXT_MUTED, &g_font_ui_bold);

    sy += 20;
    gfx_text(cx + pad, sy, "Audio", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_clipped(vx, sy, cw - pad - vx + cx, audio_get_controller_name(), OG_TEXT, &g_font_ui);

    uint64_t pmm_used = pmm_get_used_bytes(), pmm_total = pmm_get_total_bytes();
    sy += 32;
    gfx_text(cx + pad, sy, "Physical RAM", OG_TEXT, &g_font_ui_bold);
    gfx_text_dec(cx + cw - pad - 88, sy, pmm_used / (1024 * 1024), acc_glow, &g_font_ui_bold);
    gfx_text(cx + cw - pad - 60, sy, "/", OG_TEXT_DIM, &g_font_ui);
    gfx_text_dec(cx + cw - pad - 48, sy, pmm_total / (1024 * 1024), OG_TEXT_MUTED, &g_font_ui);
    gfx_text(cx + cw - pad - 20, sy, "MB", OG_TEXT_DIM, &g_font_ui);
    draw_bar(cx + pad, sy + 20, cw - pad * 2, 10, pmm_used, pmm_total);

    size_t heap_used = heap_get_used_bytes(), heap_total = heap_get_total_bytes();
    sy += 40;
    gfx_text(cx + pad, sy, "Kernel Heap", OG_TEXT, &g_font_ui_bold);
    gfx_text_dec(cx + cw - pad - 88, sy, heap_used / 1024, acc_glow, &g_font_ui_bold);
    gfx_text(cx + cw - pad - 60, sy, "/", OG_TEXT_DIM, &g_font_ui);
    gfx_text_dec(cx + cw - pad - 48, sy, heap_total / 1024, OG_TEXT_MUTED, &g_font_ui);
    gfx_text(cx + cw - pad - 20, sy, "KB", OG_TEXT_DIM, &g_font_ui);
    draw_bar(cx + pad, sy + 20, cw - pad * 2, 10, heap_used, heap_total);
}

/* ==========================================================================
 * APP 8: Nyx Monitor (Live System Monitor / Task Manager)
 * ========================================================================== */

static void sysmon_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w; (void)ch;
    uint32_t acc_glow = og_accent_glow();
    int pad = 16;

    uint64_t up_s = pit_get_ticks() / PIT_TARGET_HZ;
    gfx_text(cx + pad, cy + pad, "LIVE RESOURCE TELEMETRY", acc_glow, &g_font_ui_bold);
    gfx_text(cx + cw - pad - 150, cy + pad, ata_is_present() ? "ATA Persistent" : "Live Ramdisk",
             ata_is_present() ? OG_OK_GREEN : acc_glow, &g_font_ui_bold);

    uint64_t pmm_u = pmm_get_used_bytes(), pmm_t = pmm_get_total_bytes();
    size_t hp_u = heap_get_used_bytes(), hp_t = heap_get_total_bytes();

    int by = cy + pad + 26;
    gfx_text(cx + pad, by, "Physical RAM", OG_TEXT, &g_font_ui);
    gfx_text_dec(cx + cw - pad - 56, by, pmm_u / (1024 * 1024), acc_glow, &g_font_ui_bold);
    gfx_text(cx + cw - pad - 24, by, "MB", OG_TEXT_DIM, &g_font_ui);
    draw_bar(cx + pad, by + 18, cw - pad * 2, 10, pmm_u, pmm_t);

    by += 38;
    gfx_text(cx + pad, by, "Kernel Heap", OG_TEXT, &g_font_ui);
    gfx_text_dec(cx + cw - pad - 56, by, hp_u / 1024, acc_glow, &g_font_ui_bold);
    gfx_text(cx + cw - pad - 24, by, "KB", OG_TEXT_DIM, &g_font_ui);
    draw_bar(cx + pad, by + 18, cw - pad * 2, 10, hp_u, hp_t);

    by += 40;
    gfx_text(cx + pad, by, "Uptime:", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_dec(cx + pad + 60, by, up_s, OG_TEXT, &g_font_ui_bold);
    gfx_text(cx + pad + 92, by, "sec   |   Logical CPUs:", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_dec(cx + pad + 244, by, hw_probe_get_info()->logical_cpus, OG_TEXT, &g_font_ui_bold);

    int ly = by + 26;
    int lh = ch - (ly - cy) - pad;
    gfx_rounded_rect(cx + pad, ly, cw - pad * 2, lh, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, ly, cw - pad * 2, lh, 8, 0x24242E);
    gfx_text(cx + pad + 12, ly + 8, "PID  RING  STATE     NAME", acc_glow, &g_font_mono);
    int ry = ly + 28;
    for (size_t i = 0; i < MAX_TASKS && ry + 14 < ly + lh - 6; i++) {
        const task_t *t = sched_get_task_slot(i);
        if (!t || t->state == TASK_UNUSED) continue;
        gfx_text_dec(cx + pad + 12, ry, t->id, OG_TEXT, &g_font_mono);
        gfx_text(cx + pad + 48, ry, t->is_user ? "R3" : "R0", t->is_user ? acc_glow : OG_TEXT_MUTED, &g_font_mono);
        gfx_text(cx + pad + 88, ry, sched_state_name(t->state), OG_TEXT, &g_font_mono);
        gfx_text_clipped(cx + pad + 168, ry, cw - pad * 2 - 180, t->name, OG_TEXT, &g_font_mono);
        ry += 17;
    }
}

/* ==========================================================================
 * APP 9: Nyx Clock (Uptime, Stopwatch, Countdown Timer)
 * ========================================================================== */

static int      g_sw_running   = 0;
static uint64_t g_sw_start     = 0;
static uint64_t g_sw_accum     = 0;
static int      g_tmr_running  = 0;
static uint64_t g_tmr_end_tick = 0;
static uint64_t g_tmr_set_s    = 30;

static void format_hms(char out[12], uint64_t secs) {
    uint64_t h = (secs / 3600) % 100;
    uint64_t m = (secs / 60) % 60;
    uint64_t s = secs % 60;
    out[0] = (char)('0' + (h / 10)); out[1] = (char)('0' + (h % 10)); out[2] = ':';
    out[3] = (char)('0' + (m / 10)); out[4] = (char)('0' + (m % 10)); out[5] = ':';
    out[6] = (char)('0' + (s / 10)); out[7] = (char)('0' + (s % 10)); out[8] = '\0';
}

static void clock_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w; (void)ch;
    uint32_t acc_glow = og_accent_glow();
    uint64_t now = pit_get_ticks();
    int pad = 18;

    if (g_tmr_running && now >= g_tmr_end_tick) {
        g_tmr_running = 0;
        if (audio_is_enabled()) audio_beep(660, 120);
    }

    char upbuf[12];
    format_hms(upbuf, now / PIT_TARGET_HZ);
    gfx_text(cx + pad, cy + pad, "UPTIME CLOCK", acc_glow, &g_font_ui_bold);
    gfx_text(cx + pad, cy + pad + 20, upbuf, OG_TEXT, &g_font_display);

    /* Stopwatch */
    uint64_t sw_ticks = g_sw_accum + (g_sw_running ? (now - g_sw_start) : 0);
    char swbuf[12];
    format_hms(swbuf, sw_ticks / PIT_TARGET_HZ);
    int sy = cy + pad + 64;
    gfx_rounded_rect(cx + pad, sy, cw - pad * 2, 74, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, sy, cw - pad * 2, 74, 8, 0x24242E);
    gfx_text(cx + pad + 14, sy + 10, "STOPWATCH", OG_TEXT_MUTED, &g_font_ui_bold);
    gfx_text(cx + pad + 14, sy + 30, swbuf, OG_TEXT, &g_font_display);
    draw_btn(cx + cw - pad - 154, sy + 24, 72, 28, g_sw_running ? "Pause" : "Start", 1);
    draw_btn(cx + cw - pad - 76,  sy + 24, 64, 28, "Reset", 0);

    /* Timer */
    uint64_t rem_s = g_tmr_running ? ((g_tmr_end_tick - now + 99) / PIT_TARGET_HZ) : g_tmr_set_s;
    char tbuf[12];
    format_hms(tbuf, rem_s);
    int ty = sy + 88;
    gfx_rounded_rect(cx + pad, ty, cw - pad * 2, 92, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, ty, cw - pad * 2, 92, 8, 0x24242E);
    gfx_text(cx + pad + 14, ty + 10, "TIMER", OG_TEXT_MUTED, &g_font_ui_bold);
    gfx_text(cx + pad + 14, ty + 30, tbuf, g_tmr_running ? acc_glow : OG_TEXT, &g_font_display);
    draw_btn(cx + cw - pad - 154, ty + 20, 72, 26, g_tmr_running ? "Stop" : "Start", 1);
    draw_btn(cx + cw - pad - 76,  ty + 20, 64, 26, "Reset", 0);
    draw_btn(cx + pad + 14, ty + 60, 56, 22, "10s", 0);
    draw_btn(cx + pad + 78, ty + 60, 56, 22, "30s", 0);
    draw_btn(cx + pad + 142, ty + 60, 56, 22, "60s", 0);
}

static void clock_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    int cw = w->w - 2, pad = 18;
    uint64_t now = pit_get_ticks();
    int sy = pad + 64;
    if (ry >= sy + 24 && ry < sy + 52) {
        if (rx >= cw - pad - 154 && rx < cw - pad - 82) {
            if (g_sw_running) { g_sw_accum += now - g_sw_start; g_sw_running = 0; }
            else { g_sw_start = now; g_sw_running = 1; }
        } else if (rx >= cw - pad - 76 && rx < cw - pad - 12) {
            g_sw_running = 0; g_sw_accum = 0;
        }
        return;
    }
    int ty = sy + 88;
    if (ry >= ty + 20 && ry < ty + 46) {
        if (rx >= cw - pad - 154 && rx < cw - pad - 82) {
            if (g_tmr_running) g_tmr_running = 0;
            else { g_tmr_end_tick = now + g_tmr_set_s * PIT_TARGET_HZ; g_tmr_running = 1; }
        } else if (rx >= cw - pad - 76 && rx < cw - pad - 12) {
            g_tmr_running = 0;
        }
        return;
    }
    if (ry >= ty + 60 && ry < ty + 82) {
        if (rx >= pad + 14 && rx < pad + 70) g_tmr_set_s = 10;
        else if (rx >= pad + 78 && rx < pad + 134) g_tmr_set_s = 30;
        else if (rx >= pad + 142 && rx < pad + 198) g_tmr_set_s = 60;
        g_tmr_running = 0;
    }
}

/* ==========================================================================
 * APP 10: Nyx Draw (Lightweight 32bpp Pixel Sketch Canvas)
 * ========================================================================== */

#define DRAW_W 60
#define DRAW_H 36
static uint8_t g_canvas[DRAW_H][DRAW_W]; /* 0=empty, 1..5=palette */
static uint8_t g_brush = 1;

static uint32_t draw_palette(uint8_t idx) {
    switch (idx) {
        case 1: return og_accent_glow();
        case 2: return OG_TEXT;
        case 3: return 0x38BDF8;
        case 4: return OG_OK_GREEN;
        case 5: return 0xFBBF24;
        default: return OG_SURFACE_DARK;
    }
}

static void draw_paint_at(int rx, int ry) {
    int pad = 14;
    int gx = rx - pad;
    int gy = ry - (pad + 34);
    int cx = gx / 7;
    int cy = gy / 7;
    if (cx >= 0 && cx < DRAW_W && cy >= 0 && cy < DRAW_H) {
        g_canvas[cy][cx] = g_brush;
    }
}

static void draw_app_render(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w; (void)cw; (void)ch;
    int pad = 14;
    for (uint8_t i = 1; i <= 5; i++) {
        int bx = cx + pad + (i - 1) * 34;
        gfx_rounded_rect(bx, cy + pad, 26, 24, 6, draw_palette(i), 255);
        if (g_brush == i) gfx_rounded_outline(bx - 2, cy + pad - 2, 30, 28, 7, OG_TEXT);
    }
    draw_btn(cx + cw - pad - 68, cy + pad, 68, 24, "Clear", 0);

    int oy = cy + pad + 34;
    gfx_rounded_rect(cx + pad - 1, oy - 1, DRAW_W * 7 + 2, DRAW_H * 7 + 2, 4, 0x24242E, 255);
    for (int y = 0; y < DRAW_H; y++) {
        for (int x = 0; x < DRAW_W; x++) {
            uint8_t p = g_canvas[y][x];
            gfx_rect(cx + pad + x * 7, oy + y * 7, 7, 7,
                     p ? draw_palette(p) : OG_SURFACE_DARK);
        }
    }
}

static void draw_app_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    int pad = 14, cw = w->w - 2;
    if (ry >= pad && ry < pad + 24) {
        for (uint8_t i = 1; i <= 5; i++) {
            int bx = pad + (i - 1) * 34;
            if (rx >= bx && rx < bx + 26) { g_brush = i; return; }
        }
        if (rx >= cw - pad - 68 && rx < cw - pad) {
            for (int y = 0; y < DRAW_H; y++)
                for (int x = 0; x < DRAW_W; x++) g_canvas[y][x] = 0;
            return;
        }
    }
    draw_paint_at(rx, ry);
}

static void draw_app_drag(win_t *w, int rx, int ry) {
    (void)w;
    draw_paint_at(rx, ry);
}

/* ==========================================================================
 * APP 11: Nyx Pkg (Offline Bundled ELF64 App Manager)
 * ========================================================================== */

static void pkg_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w; (void)ch;
    uint32_t acc_glow = og_accent_glow();
    int pad = 16;

    gfx_text(cx + pad, cy + pad, "OFFLINE BUNDLED PACKAGES (/bin/*.elf)", acc_glow, &g_font_ui_bold);
    gfx_text(cx + pad, cy + pad + 18, "Statically linked libnyx Ring 3 binaries with isolated CR3.",
             OG_TEXT_MUTED, &g_font_ui);

    static const char *const pkgs[3][3] = {
        { "/bin/hello.elf",   "PID, caps, ticks, reads /etc/motd",      "CON|CLK|FSR" },
        { "/bin/sysstat.elf", "Prints Ring 3 CR3 isolation & uptime",   "CON|CLK|FSR" },
        { "/bin/nyxcat.elf",  "Displays /etc/nyx.conf via CAP_FS_READ", "CON|CLK|FSR" },
    };

    for (int i = 0; i < 3; i++) {
        int ry = cy + pad + 48 + i * 68;
        gfx_rounded_rect(cx + pad, ry, cw - pad * 2, 58, 8, OG_SURFACE_DARK, 240);
        gfx_rounded_outline(cx + pad, ry, cw - pad * 2, 58, 8, 0x24242E);
        gfx_text(cx + pad + 14, ry + 10, pkgs[i][0], OG_TEXT, &g_font_ui_bold);
        gfx_text(cx + pad + 14, ry + 30, pkgs[i][1], OG_TEXT_MUTED, &g_font_ui);
        gfx_text(cx + cw - pad - 186, ry + 20, pkgs[i][2], OG_OK_GREEN, &g_font_mono);
        draw_btn(cx + cw - pad - 76, ry + 16, 62, 26, "Run", 1);
    }
}

static void pkg_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    static const char *const cmds[3] = {
        "exec /bin/hello.elf",
        "exec /bin/sysstat.elf",
        "exec /bin/nyxcat.elf",
    };
    int pad = 16, cw = w->w - 2;
    for (int i = 0; i < 3; i++) {
        int y = pad + 48 + i * 68;
        if (rx >= cw - pad - 76 && rx < cw - pad - 14 && ry >= y + 16 && ry < y + 42) {
            apps_run_in_term(cmds[i]);
            return;
        }
    }
}

/* ==========================================================================
 * APP 12: Nyx Vault (Authenticated NYXVLT01: PBKDF2 + ChaCha20 + HMAC-SHA256)
 * ========================================================================== */

#define VAULT_MAX      512
#define VAULT_BLOB_MAX (NYX_VAULT_HDR_LEN + VAULT_MAX + CRYPTO_TAG_LEN)

static char    g_vault_buf[VAULT_MAX] = "";
static size_t  g_vault_len = 0;
static int     g_vault_unlocked = 0;
static char    g_vault_pin[NYX_PIN_MAX] = "";
static uint8_t g_vault_blob[VAULT_BLOB_MAX];
static char    g_vault_msg[72] = "";

static void vault_lock(void) {
    crypto_memzero(g_vault_buf, sizeof(g_vault_buf));
    crypto_memzero(g_vault_pin, sizeof(g_vault_pin));
    g_vault_len = 0;
    g_vault_unlocked = 0;
    a_copy(g_vault_msg, "Locked (keys zeroed)", sizeof(g_vault_msg));
}

static void vault_unlock(void) {
    size_t pl = a_strlen(g_vault_pin);
    if (pl == 0 && config_has_pin()) {
        a_copy(g_vault_msg, "Enter passphrase to unlock.", sizeof(g_vault_msg));
        return;
    }
    const char *pass = (pl > 0) ? g_vault_pin : "nyx-default";
    size_t pass_len = a_strlen(pass);

    int64_t n = nyxfs_read_raw("/etc/vault.bin", g_vault_blob, sizeof(g_vault_blob));
    if (n > 0) {
        uint16_t cnt = 0;
        size_t pt_len = 0;
        int rc = vault_open((const uint8_t *)pass, pass_len,
                            g_vault_blob, (size_t)n,
                            &cnt, (uint8_t *)g_vault_buf, VAULT_MAX - 1, &pt_len);
        if (rc == -2) {
            crypto_memzero(g_vault_pin, sizeof(g_vault_pin));
            crypto_memzero(g_vault_buf, sizeof(g_vault_buf));
            a_copy(g_vault_msg, "Invalid passphrase (authentication failed)", sizeof(g_vault_msg));
            return;
        }
        if (rc != 0) {
            a_copy(g_vault_msg, "Corrupt vault envelope.", sizeof(g_vault_msg));
            return;
        }
        g_vault_len = pt_len;
        g_vault_buf[g_vault_len] = '\0';
        g_vault_unlocked = 1;
        a_copy(g_vault_msg, "HMAC verified & unlocked (NYXVLT01)", sizeof(g_vault_msg));
    } else {
        a_copy(g_vault_buf, "Authenticated Vault (NYXVLT01).\nType secrets and click Save.", VAULT_MAX);
        g_vault_len = a_strlen(g_vault_buf);
        g_vault_unlocked = 1;
        a_copy(g_vault_msg, "New vault ready (will seal with passphrase)", sizeof(g_vault_msg));
    }
}

static void vault_save(void) {
    const char *pass = (g_vault_pin[0] != '\0') ? g_vault_pin : (config_has_pin() ? config_get()->pin : "nyx-default");
    size_t blob_len = 0;
    if (vault_seal((const uint8_t *)pass, a_strlen(pass), 1,
                   (const uint8_t *)g_vault_buf, g_vault_len,
                   g_vault_blob, sizeof(g_vault_blob), &blob_len) != 0) {
        a_copy(g_vault_msg, "Vault seal failed.", sizeof(g_vault_msg));
        return;
    }
    if (nyxfs_write("/etc/vault.bin", (const char *)g_vault_blob, blob_len) == 0) {
        if (ata_is_present() && !config_get()->live_mode) (void)nyxfs_sync();
        a_copy(g_vault_msg, "Sealed (ChaCha20+HMAC) -> /etc/vault.bin", sizeof(g_vault_msg));
    }
}

static void vault_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    uint32_t acc_glow = og_accent_glow();
    int pad = 16;

    gfx_text(cx + pad, cy + pad, "NYX VAULT  (NYXVLT01 - AUTHENTICATED)", acc_glow, &g_font_ui_bold);
    gfx_text_clipped(cx + pad, cy + pad + 18, cw - 32, crypto_entropy_source(), OG_TEXT_DIM, &g_font_mono);

    if (!g_vault_unlocked) {
        gfx_rounded_rect(cx + pad, cy + pad + 48, cw - pad * 2, 148, 10, OG_SURFACE_DARK, 240);
        gfx_rounded_outline(cx + pad, cy + pad + 48, cw - pad * 2, 148, 10, 0x24242E);
        gfx_text(cx + pad + 20, cy + pad + 68, "Enter vault passphrase (PBKDF2 2048 + HMAC-SHA256):",
                 OG_TEXT, &g_font_ui_bold);
        char stars[NYX_PIN_MAX];
        size_t pl = a_strlen(g_vault_pin);
        for (size_t i = 0; i < pl; i++) stars[i] = '*';
        stars[pl] = '\0';
        gfx_rounded_rect(cx + pad + 20, cy + pad + 96, cw - pad * 2 - 40, 32, 7, OG_SURFACE_ELEVATED, 245);
        gfx_rounded_outline(cx + pad + 20, cy + pad + 96, cw - pad * 2 - 40, 32, 7, og_accent());
        gfx_text(cx + pad + 32, cy + pad + 104, (pl > 0) ? stars : "Passphrase...",
                 (pl > 0) ? OG_TEXT : OG_TEXT_DIM, &g_font_mono);
        draw_btn(cx + pad + 20, cy + pad + 142, 120, 28, "Unlock", 1);
        if (g_vault_msg[0]) gfx_text_clipped(cx + pad + 154, cy + pad + 148, cw - 200, g_vault_msg, acc_glow, &g_font_ui_bold);
        return;
    }

    draw_btn(cx + pad, cy + pad + 42, 86, 26, "Save", 1);
    draw_btn(cx + pad + 96, cy + pad + 42, 86, 26, "Lock", 0);
    if (g_vault_msg[0]) gfx_text_clipped(cx + pad + 194, cy + pad + 48, cw - 220, g_vault_msg, OG_OK_GREEN, &g_font_ui);

    int ed_y = cy + pad + 78, ed_h = ch - pad * 2 - 78;
    gfx_rounded_rect(cx + pad, ed_y, cw - pad * 2, ed_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, ed_y, cw - pad * 2, ed_h, 8, 0x24242E);
    int px = cx + pad + 14, py = ed_y + 12, cur_x = px;
    for (size_t i = 0; i < g_vault_len && py + 12 < ed_y + ed_h - 8; i++) {
        char c = g_vault_buf[i];
        if (c == '\n') { cur_x = px; py += g_font_mono.line_height; continue; }
        char s[2] = { c, '\0' };
        int adv = gfx_text_measure(s, &g_font_mono);
        if (cur_x + adv > cx + cw - pad - 14) { cur_x = px; py += g_font_mono.line_height; }
        gfx_text(cur_x, py, s, OG_TEXT, &g_font_mono);
        cur_x += adv;
    }
}

static void vault_click(win_t *w, int rx, int ry, int button) {
    (void)w; (void)button;
    int pad = 16;
    if (!g_vault_unlocked) {
        if (rx >= pad + 20 && rx < pad + 140 && ry >= pad + 142 && ry < pad + 170) vault_unlock();
        return;
    }
    if (ry >= pad + 42 && ry < pad + 68) {
        if (rx >= pad && rx < pad + 86) vault_save();
        else if (rx >= pad + 96 && rx < pad + 182) vault_lock();
    }
}

static void vault_key(win_t *w, char key) {
    (void)w;
    if (!g_vault_unlocked) {
        size_t pl = a_strlen(g_vault_pin);
        if (key == '\n') vault_unlock();
        else if (key == '\b' && pl > 0) g_vault_pin[pl - 1] = '\0';
        else if (key >= 0x20 && key <= 0x7E && pl + 1 < NYX_PIN_MAX) {
            g_vault_pin[pl] = key; g_vault_pin[pl + 1] = '\0';
        }
        return;
    }
    if (key == '\b' && g_vault_len > 0) g_vault_buf[--g_vault_len] = '\0';
    else if ((key == '\n' || (key >= 0x20 && key <= 0x7E)) && g_vault_len + 1 < VAULT_MAX) {
        g_vault_buf[g_vault_len++] = key;
        g_vault_buf[g_vault_len] = '\0';
    }
}

/* ==========================================================================
 * APP 13: Nyx Viewer (Read-Only Text / Hex Inspector)
 * ========================================================================== */

static int g_view_idx = 0;
static int g_view_hex = 0;

static void viewer_next(void) {
    for (int s = 1; s <= NYXFS_MAX_NODES; s++) {
        int i = (g_view_idx + s) % NYXFS_MAX_NODES;
        const nyxfs_node_t *n = nyxfs_get_node((size_t)i);
        if (n && n->type == NYXFS_FILE) { g_view_idx = i; return; }
    }
}

static void viewer_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    const nyxfs_node_t *n = nyxfs_get_node((size_t)g_view_idx);
    if (!n || n->type != NYXFS_FILE) { viewer_next(); n = nyxfs_get_node((size_t)g_view_idx); }
    int pad = 14;
    draw_btn(cx + pad, cy + pad, 76, 24, "Next File", 0);
    draw_btn(cx + pad + 84, cy + pad, 86, 24, g_view_hex ? "Text Mode" : "Hex Mode", 1);
    if (n) {
        gfx_text_clipped(cx + pad + 182, cy + pad + 4, cw - 200, n->path, og_accent_glow(), &g_font_ui_bold);
    }

    int py = cy + pad + 34, ph = ch - pad * 2 - 34;
    gfx_rounded_rect(cx + pad, py, cw - pad * 2, ph, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, py, cw - pad * 2, ph, 8, 0x24242E);
    if (!n || n->type != NYXFS_FILE || !n->data) return;

    if (g_view_hex) {
        static const char hx[] = "0123456789ABCDEF";
        int ry = py + 10;
        size_t max_b = (n->size > 160) ? 160 : n->size;
        for (size_t off = 0; off < max_b && ry + 14 < py + ph - 6; off += 8) {
            char line[64];
            size_t lp = 0;
            line[lp++] = hx[(off >> 4) & 0xF]; line[lp++] = hx[off & 0xF];
            line[lp++] = ':'; line[lp++] = ' ';
            for (size_t k = 0; k < 8 && off + k < max_b; k++) {
                uint8_t b = (uint8_t)n->data[off + k];
                line[lp++] = hx[b >> 4]; line[lp++] = hx[b & 0xF]; line[lp++] = ' ';
            }
            line[lp++] = ' ';
            for (size_t k = 0; k < 8 && off + k < max_b; k++) {
                char chv = n->data[off + k];
                line[lp++] = (chv >= 0x20 && chv <= 0x7E) ? chv : '.';
            }
            line[lp] = '\0';
            gfx_text(cx + pad + 14, ry, line, OG_TEXT, &g_font_mono);
            ry += g_font_mono.line_height;
        }
    } else {
        int px = cx + pad + 14, ry = py + 10, cur_x = px;
        size_t max_b = (n->size > 512) ? 512 : n->size;
        for (size_t i = 0; i < max_b && ry + 12 < py + ph - 6; i++) {
            char c = n->data[i];
            if (c == '\n') { cur_x = px; ry += g_font_mono.line_height; continue; }
            if (c < 0x20 || c > 0x7E) c = '.';
            char s[2] = { c, '\0' };
            int adv = gfx_text_measure(s, &g_font_mono);
            if (cur_x + adv > cx + cw - pad - 14) { cur_x = px; ry += g_font_mono.line_height; }
            gfx_text(cur_x, ry, s, OG_TEXT, &g_font_mono);
            cur_x += adv;
        }
    }
}

static void viewer_click(win_t *w, int rx, int ry, int button) {
    (void)w; (void)button;
    int pad = 14;
    if (ry >= pad && ry < pad + 24) {
        if (rx >= pad && rx < pad + 76) viewer_next();
        else if (rx >= pad + 84 && rx < pad + 170) g_view_hex = !g_view_hex;
    }
}

/* ==========================================================================
 * APP 14: Nyx Backup (Config Snapshot & Restore inside /etc/backup/)
 * ========================================================================== */

static char g_bak_msg[72] = "Ready.";

static void backup_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w; (void)ch;
    uint32_t acc_glow = og_accent_glow();
    int pad = 18;
    char tmp[16];
    int has_nyx_bak  = (nyxfs_read("/etc/backup/nyx.conf.bak", tmp, sizeof(tmp)) >= 0);
    int has_user_bak = (nyxfs_read("/etc/backup/user.conf.bak", tmp, sizeof(tmp)) >= 0);

    gfx_text(cx + pad, cy + pad, "NYX BACKUP & SNAPSHOT", acc_glow, &g_font_ui_bold);
    gfx_text(cx + pad, cy + pad + 22, "Snapshots /etc/nyx.conf & /etc/user.conf into /etc/backup/.", OG_TEXT_MUTED, &g_font_ui);

    gfx_rounded_rect(cx + pad, cy + pad + 56, cw - pad * 2, 74, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, cy + pad + 56, cw - pad * 2, 74, 8, 0x24242E);
    gfx_text(cx + pad + 14, cy + pad + 70, "/etc/backup/nyx.conf.bak :", OG_TEXT_MUTED, &g_font_mono);
    gfx_text(cx + pad + 230, cy + pad + 70, has_nyx_bak ? "PRESENT" : "MISSING",
             has_nyx_bak ? OG_OK_GREEN : OG_TEXT_DIM, &g_font_mono);
    gfx_text(cx + pad + 14, cy + pad + 96, "/etc/backup/user.conf.bak:", OG_TEXT_MUTED, &g_font_mono);
    gfx_text(cx + pad + 230, cy + pad + 96, has_user_bak ? "PRESENT" : "MISSING",
             has_user_bak ? OG_OK_GREEN : OG_TEXT_DIM, &g_font_mono);

    draw_btn(cx + pad, cy + pad + 148, 154, 32, "Create Snapshot", 1);
    draw_btn(cx + pad + 168, cy + pad + 148, 154, 32, "Restore Snapshot", 0);
    gfx_text(cx + pad, cy + pad + 196, g_bak_msg, OG_OK_GREEN, &g_font_ui_bold);
}

static void backup_click(win_t *w, int rx, int ry, int button) {
    (void)w; (void)button;
    int pad = 18;
    if (ry >= pad + 148 && ry < pad + 180) {
        if (rx >= pad && rx < pad + 154) {
            int rc = run_config_backup();
            if (rc == 1) a_copy(g_bak_msg, "Snapshot saved & synced to ATA disk.", sizeof(g_bak_msg));
            else if (rc == 2) a_copy(g_bak_msg, "Snapshot saved in RAM disk.", sizeof(g_bak_msg));
            else a_copy(g_bak_msg, "Backup failed.", sizeof(g_bak_msg));
        } else if (rx >= pad + 168 && rx < pad + 322) {
            char b1[512], b2[256];
            int ok = 0;
            int64_t n1 = nyxfs_read("/etc/backup/nyx.conf.bak", b1, sizeof(b1));
            if (n1 >= 0) ok |= (nyxfs_write("/etc/nyx.conf", b1, (size_t)n1) == 0);
            int64_t n2 = nyxfs_read("/etc/backup/user.conf.bak", b2, sizeof(b2));
            if (n2 >= 0) ok |= (nyxfs_write("/etc/user.conf", b2, (size_t)n2) == 0);
            if (ok) {
                config_load();
                if (ata_is_present() && !config_get()->live_mode) (void)nyxfs_sync();
                a_copy(g_bak_msg, "Restored & reloaded config!", sizeof(g_bak_msg));
            } else {
                a_copy(g_bak_msg, "No backup snapshot found.", sizeof(g_bak_msg));
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Register all 15 native Obsidian Glass 2.5 apps
 * -------------------------------------------------------------------------- */

void apps_open_settings_tab(int tab) {
    if (tab >= 0 && tab < 7) g_set_tab = tab;
    g_set_saved = 0;
    wm_open_or_focus(6);
}

void apps_open_in_viewer(const char *path) {
    if (!path) return;
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        const nyxfs_node_t *n = nyxfs_get_node((size_t)i);
        if (n && n->type == NYXFS_FILE && a_streq(n->path, path)) {
            g_view_idx = i;
            break;
        }
    }
    wm_open_or_focus(13);
}

void apps_menu_action(int win_id, int action) {
    if (action == 0) { /* File -> New */
        if (win_id == 4) pad_new_file();
        else if (win_id == 0) term_clear();
    } else if (action == 1) { /* File -> Save */
        if (win_id == 4 && nyxfs_write(g_pad_path, g_pad_buf, g_pad_len) == 0) {
            g_pad_saved = (ata_is_present() && !config_get()->live_mode && nyxfs_sync() == 0) ? 1 : 2;
        } else if (win_id == 6) {
            int rc = config_save(1);
            g_set_saved = (rc == 1) ? 1 : 2;
        } else if (win_id == 12 && g_vault_unlocked) {
            vault_save();
        }
    } else if (action == 2) { /* Edit -> Clear */
        if (win_id == 0) term_clear();
        else if (win_id == 4) { g_pad_buf[0] = '\0'; g_pad_len = 0; }
        else if (win_id == 10) {
            for (int y = 0; y < DRAW_H; y++)
                for (int x = 0; x < DRAW_W; x++) g_canvas[y][x] = 0;
        }
    }
}

void apps_create_all(void) {
    term_clear();
    term_append_str("  Nyx OS v4.0 - Liquid Glass + Spotlight (Ctrl+Space) + Ghost Mode + NyxFS v2\n");
    term_append_str("  Try: pwd | cd /etc | ls | wc | tree / | ghost on | ls /etc | wc | cap-test\n");
    term_append_str("  Keys: Ctrl+Space Spotlight | Alt+Left/Right Snap | Ctrl+T/F/W/E/Q\n\n");

    audit_clear();

    int sw = gfx_width(), sh = gfx_height();
    int term_w = 780, term_h = 460;
    int term_x = (sw - term_w) / 2;
    int term_y = (sh - term_h) / 2 - 14;

    /* 0..7 on Dock; 0..14 all in Apps Launcher */
    win_t *w_term  = wm_create_window("Terminal", term_x, term_y, term_w, term_h, 1, 460, 260, term_draw, 0, term_key, 0);
    win_t *w_files = wm_create_window("Files - NyxFS", 160, 100, 780, 446, 1, 560, 300, files_draw, files_click, 0, 0);
    win_t *w_mon   = wm_create_window("Privacy & Tasks", 220, 88, 720, 480, 0, 0, 0, monitor_draw, monitor_click, 0, 0);
    win_t *w_web   = wm_create_window("Nyx Web", 190, 96, 760, 480, 1, 520, 280, web_draw, web_click, web_key, 0);
    win_t *w_pad   = wm_create_window("Nyx Pad", 280, 118, 640, 410, 1, 440, 260, pad_draw, pad_click, pad_key, 0);
    win_t *w_calc  = wm_create_window("Nyx Calc", 492, 160, 296, 366, 0, 0, 0, calc_draw, calc_click, 0, 0);
    win_t *w_set   = wm_create_window("Settings", 270, 96, 720, 430, 0, 0, 0, settings_draw, settings_click, settings_key, 0);
    win_t *w_about = wm_create_window("About Nyx", 370, 130, 540, 360, 0, 0, 0, about_draw, 0, 0, 0);
    win_t *w_smon  = wm_create_window("Nyx Monitor", 260, 110, 560, 390, 0, 0, 0, sysmon_draw, 0, 0, 0);
    win_t *w_clk   = wm_create_window("Nyx Clock", 410, 140, 420, 330, 0, 0, 0, clock_draw, clock_click, 0, 0);
    win_t *w_draw  = wm_create_window("Nyx Draw", 360, 126, 452, 340, 0, 0, 0, draw_app_render, draw_app_click, 0, 0);
    win_t *w_pkg   = wm_create_window("Nyx Pkg", 300, 130, 580, 310, 0, 0, 0, pkg_draw, pkg_click, 0, 0);
    win_t *w_vault = wm_create_window("Nyx Vault", 310, 120, 540, 350, 0, 0, 0, vault_draw, vault_click, vault_key, 0);
    win_t *w_view  = wm_create_window("Nyx Viewer", 250, 108, 660, 390, 1, 460, 260, viewer_draw, viewer_click, 0, 0);
    win_t *w_bak   = wm_create_window("Nyx Backup", 350, 140, 480, 290, 0, 0, 0, backup_draw, backup_click, 0, 0);

    if (w_term)  wm_set_window_meta(w_term->id,  "Ctrl+T", "CAP_ADMIN",   0);
    if (w_files) wm_set_window_meta(w_files->id, "Ctrl+F", "CAP_FS_RW",   0);
    if (w_mon)   wm_set_window_meta(w_mon->id,   "",       "CAP_ADMIN",   0);
    if (w_web)   wm_set_window_meta(w_web->id,   "Ctrl+W", "CAP_NET",     0);
    if (w_pad)   wm_set_window_meta(w_pad->id,   "Ctrl+E", "CAP_FS_RW",   0);
    if (w_calc)  wm_set_window_meta(w_calc->id,  "",       "CAP_NONE",    0);
    if (w_set)   wm_set_window_meta(w_set->id,   "",       "CAP_FS_RW",   0);
    if (w_about) wm_set_window_meta(w_about->id, "",       "CAP_NONE",    0);
    if (w_smon)  wm_set_window_meta(w_smon->id,  "",       "CAP_CLOCK",   0);
    if (w_clk)   wm_set_window_meta(w_clk->id,   "",       "CAP_CLOCK",   0);
    if (w_draw)  wm_set_window_meta(w_draw->id,  "",       "CAP_NONE",    draw_app_drag);
    if (w_pkg)   wm_set_window_meta(w_pkg->id,   "",       "CAP_FS_READ", 0);
    if (w_vault) wm_set_window_meta(w_vault->id, "",       "CAP_FS_RW",   0);
    if (w_view)  wm_set_window_meta(w_view->id,  "",       "CAP_FS_READ", 0);
    if (w_bak)   wm_set_window_meta(w_bak->id,   "",       "CAP_FS_RW",   0);

    if (w_files) w_files->visible = 0;
    if (w_mon)   w_mon->visible   = 0;
    if (w_web)   w_web->visible   = 0;
    if (w_pad)   w_pad->visible   = 0;
    if (w_calc)  w_calc->visible  = 0;
    if (w_set)   w_set->visible   = 0;
    if (w_about) w_about->visible = 0;
    if (w_smon)  w_smon->visible  = 0;
    if (w_clk)   w_clk->visible   = 0;
    if (w_draw)  w_draw->visible  = 0;
    if (w_pkg)   w_pkg->visible   = 0;
    if (w_vault) w_vault->visible = 0;
    if (w_view)  w_view->visible  = 0;
    if (w_bak)   w_bak->visible   = 0;

    if (w_term) wm_open_or_focus(w_term->id);
}
