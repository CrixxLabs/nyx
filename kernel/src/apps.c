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
    dst[i] = '\0';
}

static void a_append(char *dst, size_t cap, size_t *pos, const char *s) {
    while (s && *s && *pos + 1 < cap) {
        dst[(*pos)++] = *s++;
    }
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
            term_append_str("  Already running Obsidian Glass 2.0. Press ESC for CLI.\n");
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
 * APP 1: Files - NyxFS (resizable browser + ELF64 runner)
 * ========================================================================== */

static int  g_files_selected = -1;
static char g_elf_out[8][76];
static int  g_elf_out_count = 0;
static int  g_elf_out_col   = 0;

static void elf_out_clear(void) {
    for (int i = 0; i < 8; i++) g_elf_out[i][0] = '\0';
    g_elf_out_count = 1;
    g_elf_out_col   = 0;
}

static void elf_out_capture(char c) {
    if (c == '\r') return;
    if (c == '\n') {
        if (g_elf_out_count < 8) {
            g_elf_out_count++;
        } else {
            for (int i = 1; i < 8; i++) a_copy(g_elf_out[i - 1], g_elf_out[i], 76);
        }
        g_elf_out[g_elf_out_count - 1][0] = '\0';
        g_elf_out_col = 0;
        return;
    }
    if (g_elf_out_col < 75 && c >= 0x20 && c <= 0x7E) {
        g_elf_out[g_elf_out_count - 1][g_elf_out_col++] = c;
        g_elf_out[g_elf_out_count - 1][g_elf_out_col]   = '\0';
    }
}

static void files_ensure_selection(void) {
    if (g_files_selected >= 0 && g_files_selected < NYXFS_MAX_NODES) {
        const nyxfs_node_t *n = nyxfs_get_node((size_t)g_files_selected);
        if (n && n->type != NYXFS_FREE) return;
    }
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        const nyxfs_node_t *n = nyxfs_get_node((size_t)i);
        if (n && n->type == NYXFS_FILE) { g_files_selected = i; return; }
    }
    g_files_selected = -1;
}

static void files_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    files_ensure_selection();
    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();
    uint32_t acc_soft = og_accent_soft();

    int pad = 14;
    int left_w = 248;
    int right_x = cx + pad + left_w + 10;
    int right_w = cw - pad * 2 - left_w - 10;

    gfx_rounded_rect(cx + pad, cy + pad, left_w, ch - pad * 2, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, cy + pad, left_w, ch - pad * 2, 8, 0x24242E);
    gfx_rounded_rect(right_x, cy + pad, right_w, ch - pad * 2, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(right_x, cy + pad, right_w, ch - pad * 2, 8, 0x24242E);

    gfx_text(cx + pad + 14, cy + pad + 10, "NYXFS NODES", acc_glow, &g_font_ui_bold);
    gfx_rect_alpha(cx + pad + 8, cy + pad + 30, left_w - 16, 1, 0x24242E, 255);

    int row_y = cy + pad + 38;
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        const nyxfs_node_t *n = nyxfs_get_node((size_t)i);
        if (!n || n->type == NYXFS_FREE) continue;
        if (row_y + 22 > cy + ch - pad - 8) break;

        int sel = (i == g_files_selected);
        if (sel) {
            gfx_rounded_rect(cx + pad + 8, row_y - 2, left_w - 16, 20, 5, acc_soft, 230);
            gfx_rounded_rect(cx + pad + 8, row_y + 1, 3, 14, 1, acc_glow, 255);
        }

        int is_elf = (n->type == NYXFS_FILE && is_elf_path(n->path));
        const char *badge = (n->type == NYXFS_DIR) ? "DIR" : (is_elf ? "ELF" : "FILE");
        uint32_t bcol = (n->type == NYXFS_DIR) ? OG_TEXT_DIM :
                        (is_elf ? OG_OK_GREEN : acc_glow);

        gfx_text(cx + pad + 16, row_y + 1, badge, bcol, &g_font_ui_bold);
        gfx_text_clipped(cx + pad + 54, row_y + 1, left_w - 66, n->path,
                         sel ? OG_TEXT : OG_TEXT_MUTED, &g_font_mono);
        row_y += 22;
    }

    if (g_files_selected < 0) {
        gfx_text(right_x + 16, cy + pad + 18, "No file selected.", OG_TEXT_MUTED, &g_font_ui);
        return;
    }
    const nyxfs_node_t *sel = nyxfs_get_node((size_t)g_files_selected);
    if (!sel) return;

    gfx_text_clipped(right_x + 14, cy + pad + 10, right_w - 90, sel->path, acc_glow, &g_font_ui_bold);
    gfx_text_dec(right_x + right_w - 64, cy + pad + 10, sel->size, OG_TEXT_MUTED, &g_font_ui);
    gfx_text(right_x + right_w - 28, cy + pad + 10, "B", OG_TEXT_DIM, &g_font_ui);
    gfx_rect_alpha(right_x + 8, cy + pad + 30, right_w - 16, 1, 0x24242E, 255);

    if (sel->type == NYXFS_DIR) {
        gfx_text(right_x + 16, cy + pad + 44, "Directory container node.", OG_TEXT_MUTED, &g_font_ui);
        return;
    }

    if (is_elf_path(sel->path)) {
        gfx_text(right_x + 16, cy + pad + 44, "Standalone ELF64 (libnyx C userland, isolated CR3)",
                 OG_OK_GREEN, &g_font_ui_bold);

        int bx = right_x + 16;
        int by = cy + pad + 68;
        gfx_rounded_rect(bx, by, 108, 26, 6, acc_soft, 240);
        gfx_rounded_outline(bx, by, 108, 26, 6, acc);
        gfx_text(bx + 26, by + 5, "Run ELF", OG_TEXT, &g_font_ui_bold);

        int oy = cy + pad + 108;
        for (int i = 0; i < g_elf_out_count && oy + 14 < cy + ch - pad - 8; i++) {
            gfx_text_clipped(right_x + 16, oy, right_w - 32, g_elf_out[i], OG_TEXT, &g_font_mono);
            oy += g_font_mono.line_height;
        }
        return;
    }

    char buf[768];
    int64_t len = nyxfs_read(sel->path, buf, sizeof(buf));
    if (len <= 0) {
        gfx_text(right_x + 16, cy + pad + 44, "(empty file)", OG_TEXT_MUTED, &g_font_ui);
        return;
    }

    int px = right_x + 16;
    int py = cy + pad + 42;
    int max_x = right_x + right_w - 16;
    int cur_x = px;

    for (int64_t k = 0; k < len; k++) {
        if (buf[k] == '\n') {
            cur_x = px;
            py += g_font_mono.line_height;
            if (py + 12 > cy + ch - pad - 10) break;
            continue;
        }
        char chs[2] = { buf[k], '\0' };
        int adv = gfx_text_measure(chs, &g_font_mono);
        if (cur_x + adv > max_x) {
            cur_x = px;
            py += g_font_mono.line_height;
            if (py + 12 > cy + ch - pad - 10) break;
        }
        gfx_text(cur_x, py, chs, OG_TEXT, &g_font_mono);
        cur_x += adv;
    }
}

static void files_click(win_t *w, int rx, int ry, int button) {
    (void)w;
    (void)button;
    int pad = 14, left_w = 248;

    if (g_files_selected >= 0 && g_files_selected < NYXFS_MAX_NODES) {
        const nyxfs_node_t *sel = nyxfs_get_node((size_t)g_files_selected);
        if (sel && sel->type == NYXFS_FILE && is_elf_path(sel->path)) {
            int bx = pad + left_w + 10 + 16;
            int by = pad + 68;
            if (rx >= bx && rx < bx + 108 && ry >= by && ry < by + 26) {
                elf_out_clear();
                fb_set_capture_hook(elf_out_capture);
                int pid = elf_load_and_spawn(sel->path,
                                             CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ);
                if (pid >= 0) {
                    for (int tries = 0; tries < 200; tries++) {
                        if (!sched_is_task_alive(pid)) break;
                        task_sleep(1);
                    }
                }
                fb_set_capture_hook(0);
                return;
            }
        }
    }

    if (rx < pad || rx > pad + left_w || ry < pad + 36) return;
    int target = (ry - (pad + 36)) / 22;
    int seen = 0;
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        const nyxfs_node_t *n = nyxfs_get_node((size_t)i);
        if (!n || n->type == NYXFS_FREE) continue;
        if (seen == target) { g_files_selected = i; return; }
        seen++;
    }
}

/* ==========================================================================
 * APP 2: Privacy & Tasks Monitor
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
    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();
    uint32_t acc_soft = og_accent_soft();
    int pad = 14;

    gfx_text(cx + pad, cy + pad + 4, "ACTIVE TASKS & ISOLATED CR3 MATRIX", OG_TEXT_MUTED, &g_font_ui_bold);

    int btn_w = 148;
    int btn_x = cx + cw - pad - btn_w;
    int btn_y = cy + pad - 2;
    gfx_rounded_rect(btn_x, btn_y, btn_w, 26, 6, acc_soft, 240);
    gfx_rounded_outline(btn_x, btn_y, btn_w, 26, 6, acc);
    int btw = gfx_text_measure("Run test-privacy", &g_font_ui_bold);
    gfx_text(btn_x + (btn_w - btw) / 2, btn_y + 5, "Run test-privacy", OG_TEXT, &g_font_ui_bold);

    int tbl_y = cy + pad + 32;
    int tbl_h = 148;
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
        if (ry + 14 > tbl_y + tbl_h - 8) break;

        caps_format(t->caps, caps_buf, sizeof(caps_buf));
        gfx_text_dec(cx + pad + 14, ry, t->id, OG_TEXT, &g_font_mono);
        gfx_text(cx + pad + 50, ry, t->is_user ? "R3" : "R0",
                 t->is_user ? acc_glow : OG_TEXT_MUTED, &g_font_mono);
        gfx_text(cx + pad + 80, ry, sched_state_name(t->state), OG_TEXT, &g_font_mono);
        /* Show compact lower 32 bits of CR3 physical address */
        char cr3s[11];
        static const char hex[] = "0123456789ABCDEF";
        cr3s[0] = '0'; cr3s[1] = 'x';
        for (int h = 0; h < 8; h++) cr3s[2 + h] = hex[(t->pml4_phys >> (28 - h * 4)) & 0xF];
        cr3s[10] = '\0';
        gfx_text(cx + pad + 148, ry, cr3s, OG_TEXT_MUTED, &g_font_mono);
        gfx_text_clipped(cx + pad + 236, ry, 108, caps_buf,
                         (t->caps & CAP_ADMIN) ? OG_OK_GREEN : OG_TEXT, &g_font_mono);
        gfx_text_clipped(cx + pad + 350, ry, cw - pad * 2 - 362, t->name, OG_TEXT, &g_font_mono);
        ry += 17;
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
    int pad = 14, btn_w = 148;
    int btn_x = (w->w - 2) - pad - btn_w;
    int btn_y = pad - 2;
    if (rx >= btn_x && rx < btn_x + btn_w && ry >= btn_y && ry < btn_y + 26) {
        audit_clear();
        fb_set_capture_hook(audit_capture_char);
        shell_execute("test-privacy");
        shell_execute("test-net-privacy");
        fb_set_capture_hook(0);
    }
}

/* ==========================================================================
 * APP 3: Nyx Web (Minimalist HTTP/1.0 Browser + HTML-to-Text Renderer)
 * ========================================================================== */

#define WEB_URL_MAX  128
#define WEB_BODY_MAX 2048
#define WEB_OUT_MAX  1024

static char g_web_url[WEB_URL_MAX]   = "http://example.com";
static size_t g_web_url_len          = 18;
static char g_web_status[96]         = "Ready. Press Enter or click Go (CAP_NET required).";
static char g_web_rendered[WEB_OUT_MAX];
static int  g_web_ok                 = 0;

static void html_to_text(const char *html, size_t in_len, char *out, size_t cap) {
    size_t i = 0, o = 0;
    int in_skip = 0; /* 1 inside <script> or <style> */
    int last_nl = 1;

    while (i < in_len && o + 2 < cap) {
        if (html[i] == '<') {
            if (ci_starts(html + i, "<script")) { in_skip = 1; }
            else if (ci_starts(html + i, "</script")) { in_skip = 0; }
            else if (ci_starts(html + i, "<style")) { in_skip = 1; }
            else if (ci_starts(html + i, "</style")) { in_skip = 0; }
            else if (!in_skip) {
                if (ci_starts(html + i, "<br") || ci_starts(html + i, "</p") ||
                    ci_starts(html + i, "</h1") || ci_starts(html + i, "</h2") ||
                    ci_starts(html + i, "</title") || ci_starts(html + i, "</div") ||
                    ci_starts(html + i, "<li")) {
                    if (!last_nl) { out[o++] = '\n'; last_nl = 1; }
                    if (ci_starts(html + i, "</h1") || ci_starts(html + i, "</p")) {
                        if (o + 1 < cap) out[o++] = '\n';
                    }
                    if (ci_starts(html + i, "<li") && o + 2 < cap) {
                        out[o++] = '-'; out[o++] = ' '; last_nl = 0;
                    }
                } else if (ci_starts(html + i, "<h1") || ci_starts(html + i, "<h2")) {
                    if (!last_nl) { out[o++] = '\n'; }
                    if (o + 2 < cap) { out[o++] = '#'; out[o++] = ' '; last_nl = 0; }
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

static void web_fetch(void) {
    static char raw_body[WEB_BODY_MAX];
    http_response_t resp;

    if (!net_is_up()) {
        g_web_ok = 0;
        a_copy(g_web_status, "Network offline (no E1000 link).", sizeof(g_web_status));
        g_web_rendered[0] = '\0';
        return;
    }

    int rc = http_get(g_web_url, &resp, raw_body, sizeof(raw_body));
    if (rc == -2) {
        g_web_ok = 0;
        a_copy(g_web_status, "HTTPS/TLS not yet supported - use http:// URLs.", sizeof(g_web_status));
        g_web_rendered[0] = '\0';
        return;
    }
    if (rc == -3) {
        g_web_ok = 0;
        a_copy(g_web_status, "DNS resolution failed (10.0.2.3:53).", sizeof(g_web_status));
        g_web_rendered[0] = '\0';
        return;
    }
    if (rc == -4) {
        g_web_ok = 0;
        a_copy(g_web_status, "TCP connect failed (handshake timeout/reset).", sizeof(g_web_status));
        g_web_rendered[0] = '\0';
        return;
    }
    if (rc != 0) {
        g_web_ok = 0;
        a_copy(g_web_status, "HTTP request failed (CAP_NET or network error).", sizeof(g_web_status));
        g_web_rendered[0] = '\0';
        return;
    }

    g_web_ok = 1;
    size_t sp = 0;
    g_web_status[0] = '\0';
    a_append(g_web_status, sizeof(g_web_status), &sp, resp.status_line);
    a_append(g_web_status, sizeof(g_web_status), &sp, "  |  CAP_NET OK  |  ");

    char nbuf[16];
    int r = 0;
    size_t bval = resp.body_len;
    if (bval == 0) { nbuf[r++] = '0'; }
    else {
        char rev[16]; int k = 0;
        while (bval > 0 && k < 15) { rev[k++] = (char)('0' + (bval % 10)); bval /= 10; }
        while (k > 0) nbuf[r++] = rev[--k];
    }
    nbuf[r] = '\0';
    a_append(g_web_status, sizeof(g_web_status), &sp, nbuf);
    a_append(g_web_status, sizeof(g_web_status), &sp, " B");

    html_to_text(raw_body, resp.body_len, g_web_rendered, sizeof(g_web_rendered));
}

static void web_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();
    uint32_t acc_soft = og_accent_soft();
    int pad = 14;

    /* Address bar + Go button */
    int bar_w = cw - pad * 2 - 74;
    gfx_rounded_rect(cx + pad, cy + pad, bar_w, 28, 7, OG_SURFACE_DARK, 245);
    gfx_rounded_outline(cx + pad, cy + pad, bar_w, 28, 7, OG_BORDER_LIGHT);
    gfx_text_clipped(cx + pad + 12, cy + pad + 7, bar_w - 24, g_web_url, OG_TEXT, &g_font_mono);
    int cur_x = cx + pad + 12 + gfx_text_measure(g_web_url, &g_font_mono) + 1;
    if (cur_x + 6 < cx + pad + bar_w - 6) {
        gfx_rounded_rect(cur_x, cy + pad + 8, 2, 13, 1, acc_glow, 240);
    }

    int go_x = cx + pad + bar_w + 8;
    gfx_rounded_rect(go_x, cy + pad, 66, 28, 7, acc_soft, 240);
    gfx_rounded_outline(go_x, cy + pad, 66, 28, 7, acc);
    int gtw = gfx_text_measure("Go", &g_font_ui_bold);
    gfx_text(go_x + (66 - gtw) / 2, cy + pad + 6, "Go", OG_TEXT, &g_font_ui_bold);

    /* Status strip */
    gfx_text_clipped(cx + pad + 4, cy + pad + 35, cw - pad * 2 - 8,
                     g_web_status, g_web_ok ? OG_OK_GREEN : OG_TEXT_MUTED, &g_font_ui);

    /* Reading pane */
    int pane_y = cy + pad + 56;
    int pane_h = ch - pad * 2 - 56;
    gfx_rounded_rect(cx + pad, pane_y, cw - pad * 2, pane_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, pane_y, cw - pad * 2, pane_h, 8, 0x24242E);

    if (g_web_rendered[0] == '\0') {
        gfx_text(cx + pad + 18, pane_y + 20,
                 "Enter an http:// URL and click Go to fetch via Nyx TCP/IP + DNS.",
                 OG_TEXT_MUTED, &g_font_ui);
        return;
    }

    int px = cx + pad + 16;
    int py = pane_y + 14;
    int max_x = cx + cw - pad - 16;
    int cur = px;
    int is_heading = 0;

    for (size_t i = 0; g_web_rendered[i] != '\0'; i++) {
        char c = g_web_rendered[i];
        if (cur == px && c == '#') { is_heading = 1; }
        if (c == '\n') {
            cur = px;
            is_heading = 0;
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
    int pad = 14;
    int cw = w->w - 2;
    int go_x = cw - pad - 66;
    if (rx >= go_x && rx < go_x + 66 && ry >= pad && ry < pad + 28) {
        web_fetch();
    }
}

static void web_key(win_t *w, char key) {
    (void)w;
    if (key == '\b') {
        if (g_web_url_len > 0) g_web_url[--g_web_url_len] = '\0';
        return;
    }
    if (key == '\n') {
        web_fetch();
        return;
    }
    if (key >= 0x20 && key <= 0x7E && g_web_url_len < WEB_URL_MAX - 1) {
        g_web_url[g_web_url_len++] = key;
        g_web_url[g_web_url_len]   = '\0';
    }
}

/* ==========================================================================
 * APP 4: Nyx Pad (resizable persistent NyxFS text editor)
 * ========================================================================== */

#define PAD_BUF_MAX 1024

static char   g_pad_path[NYXFS_MAX_PATH];
static char   g_pad_buf[PAD_BUF_MAX];
static size_t g_pad_len    = 0;
static int    g_pad_saved  = 0;
static int    g_pad_loaded = 0;
static int    g_pad_fidx   = 0;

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

static void pad_cycle_file(void) {
    for (int step = 1; step <= NYXFS_MAX_NODES; step++) {
        int idx = (g_pad_fidx + step) % NYXFS_MAX_NODES;
        const nyxfs_node_t *n = nyxfs_get_node((size_t)idx);
        if (pad_is_text_file(n)) { g_pad_fidx = idx; pad_load_path(n->path); return; }
    }
}

static void pad_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    if (!g_pad_loaded) pad_load_path("/home/user/readme.txt");
    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();
    uint32_t acc_soft = og_accent_soft();

    int pad = 14;
    gfx_text_clipped(cx + pad, cy + pad + 4, cw - 190, g_pad_path, acc_glow, &g_font_ui_bold);

    int next_x = cw - pad - 140;
    int save_x = cw - pad - 66;
    gfx_rounded_rect(cx + next_x, cy + pad - 2, 66, 26, 6, OG_SURFACE_ELEVATED, 240);
    gfx_rounded_outline(cx + next_x, cy + pad - 2, 66, 26, 6, OG_BORDER_LIGHT);
    gfx_text(cx + next_x + 17, cy + pad + 3, "Next", OG_TEXT, &g_font_ui);

    gfx_rounded_rect(cx + save_x, cy + pad - 2, 66, 26, 6, acc_soft, 240);
    gfx_rounded_outline(cx + save_x, cy + pad - 2, 66, 26, 6, acc);
    gfx_text(cx + save_x + 16, cy + pad + 3, "Save", OG_TEXT, &g_font_ui_bold);

    int ed_y = cy + pad + 32;
    int ed_h = ch - pad * 2 - 58;
    gfx_rounded_rect(cx + pad, ed_y, cw - pad * 2, ed_h, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, ed_y, cw - pad * 2, ed_h, 8, 0x24242E);

    int px = cx + pad + 14;
    int py = ed_y + 12;
    int max_x = cx + cw - pad - 14;
    int cur_x = px;

    for (size_t i = 0; i < g_pad_len; i++) {
        char c = g_pad_buf[i];
        if (c == '\n') { cur_x = px; py += g_font_mono.line_height; continue; }
        char chs[2] = { c, '\0' };
        int adv = gfx_text_measure(chs, &g_font_mono);
        if (cur_x + adv > max_x) { cur_x = px; py += g_font_mono.line_height; }
        if (py + 12 < ed_y + ed_h - 8) gfx_text(cur_x, py, chs, OG_TEXT, &g_font_mono);
        cur_x += adv;
    }

    if (py + 12 < ed_y + ed_h - 8) gfx_rounded_rect(cur_x + 1, py + 1, 6, 13, 2, acc_glow, 230);

    int fy = cy + ch - pad - 16;
    gfx_text_dec(cx + pad, fy, g_pad_len, OG_TEXT_MUTED, &g_font_ui);
    gfx_text(cx + pad + 34, fy, "bytes", OG_TEXT_DIM, &g_font_ui);
    if (g_pad_saved == 1) gfx_text(cx + cw - pad - 122, fy, "Saved to ATA disk", OG_OK_GREEN, &g_font_ui_bold);
    else if (g_pad_saved == 2) gfx_text(cx + cw - pad - 122, fy, "Saved (RAM only)", OG_TEXT_MUTED, &g_font_ui);
}

static void pad_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    int cw = w->w - 2, pad = 14;
    int next_x = cw - pad - 140, save_x = cw - pad - 66;
    if (ry >= pad - 2 && ry < pad + 24) {
        if (rx >= next_x && rx < next_x + 66) pad_cycle_file();
        else if (rx >= save_x && rx < save_x + 66) {
            if (nyxfs_write(g_pad_path, g_pad_buf, g_pad_len) == 0) {
                g_pad_saved = (ata_is_present() && nyxfs_sync() == 0) ? 1 : 2;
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
    (void)w;
    (void)ch;
    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();
    uint32_t acc_soft = og_accent_soft();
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
        char buf[24];
        int len = 0;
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

    int bw = (cw - pad * 2 - 24) / 4;
    int bh = 44;
    int gy = cy + pad + 70;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            int bx = cx + pad + c * (bw + 8);
            int by = gy + r * (bh + 8);
            const char *lbl = keys[r][c];
            int is_accent = (c == 3 || lbl[0] == '=');
            int is_clear  = (lbl[0] == 'C');
            gfx_rounded_rect(bx, by, bw, bh, 9,
                             is_accent ? acc_soft : OG_SURFACE_ELEVATED, 240);
            gfx_rounded_outline(bx, by, bw, bh, 9,
                                is_accent ? acc : OG_BORDER_SUBTLE);
            int lw = gfx_text_measure(lbl, &g_font_ui_bold);
            gfx_text(bx + (bw - lw) / 2, by + 14, lbl,
                     is_clear ? acc_glow : OG_TEXT, &g_font_ui_bold);
        }
    }

    int bs_y = gy + 4 * (bh + 8);
    gfx_rounded_rect(cx + pad, bs_y, cw - pad * 2, 32, 8, OG_SURFACE_ELEVATED, 240);
    gfx_rounded_outline(cx + pad, bs_y, cw - pad * 2, 32, 8, OG_BORDER_SUBTLE);
    int bsw = gfx_text_measure("BACKSPACE", &g_font_ui_bold);
    gfx_text(cx + (cw - bsw) / 2, bs_y + 8, "BACKSPACE", OG_TEXT_MUTED, &g_font_ui_bold);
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
        int r = (ry - gy) / (bh + 8);
        int c = (rx - pad) / (bw + 8);
        if (rx >= pad && r >= 0 && r < 4 && c >= 0 && c < 4) calc_press_label(keys[r][c]);
        return;
    }
    int bs_y = gy + 4 * (bh + 8);
    if (ry >= bs_y && ry < bs_y + 32 && rx >= pad && rx < cw - pad) calc_press_label("B");
}

/* ==========================================================================
 * APP 6: Nyx Settings (live themes, audio toggle, privacy card & persist)
 * ========================================================================== */

static int g_set_saved = 0;

static void settings_save_config(void) {
    char cfg[256];
    size_t p = 0;
    cfg[0] = '\0';
    a_append(cfg, sizeof(cfg), &p, "# Nyx OS Default Privacy Policy\n");
    a_append(cfg, sizeof(cfg), &p, "telemetry=disabled\n");
    a_append(cfg, sizeof(cfg), &p, "ambient_authority=false\n");
    a_append(cfg, sizeof(cfg), &p, "default_caps=CAP_NONE\n");
    a_append(cfg, sizeof(cfg), &p, "ui_theme=");
    a_append(cfg, sizeof(cfg), &p, gfx_theme_name(gfx_get_theme()));
    a_append(cfg, sizeof(cfg), &p, "\nsound=");
    a_append(cfg, sizeof(cfg), &p, audio_is_enabled() ? "enabled\n" : "disabled\n");

    if (nyxfs_write("/etc/nyx.conf", cfg, p) == 0) {
        g_set_saved = (ata_is_present() && nyxfs_sync() == 0) ? 1 : 2;
    }
}

static void settings_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    (void)ch;
    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();
    uint32_t acc_soft = og_accent_soft();
    int pad = 18;
    og_theme_t cur = gfx_get_theme();

    gfx_text(cx + pad, cy + pad, "ACCENT THEME", acc_glow, &g_font_ui_bold);
    static const char *const tnames[3] = { "Crimson", "Ice Cyan", "Emerald" };
    static const uint32_t tcols[3]     = { 0xDC143C, 0x38BDF8, 0x34D399 };
    int bw = (cw - pad * 2 - 20) / 3;
    for (int i = 0; i < 3; i++) {
        int bx = cx + pad + i * (bw + 10);
        int by = cy + pad + 24;
        int active = ((int)cur == i);
        gfx_rounded_rect(bx, by, bw, 34, 8, active ? OG_SURFACE_HOVER : OG_SURFACE_DARK, 240);
        gfx_rounded_outline(bx, by, bw, 34, 8, active ? tcols[i] : OG_BORDER_SUBTLE);
        gfx_circle_aa(bx + 18, by + 17, 6, tcols[i], 255);
        gfx_text(bx + 32, by + 10, tnames[i], active ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui_bold);
    }

    int ay = cy + pad + 78;
    gfx_text(cx + pad, ay, "AUDIO", acc_glow, &g_font_ui_bold);
    gfx_rounded_rect(cx + pad, ay + 22, cw - pad * 2, 46, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, ay + 22, cw - pad * 2, 46, 8, 0x24242E);
    gfx_text_clipped(cx + pad + 14, ay + 30, 230, audio_get_controller_name(), OG_TEXT_MUTED, &g_font_ui);

    int tgl_x = cx + cw - pad - 184;
    gfx_rounded_rect(tgl_x, ay + 32, 82, 26, 6,
                     audio_is_enabled() ? OG_GREEN_SOFT : OG_SURFACE_ELEVATED, 240);
    gfx_rounded_outline(tgl_x, ay + 32, 82, 26, 6,
                        audio_is_enabled() ? OG_OK_GREEN : OG_BORDER_SUBTLE);
    gfx_text(tgl_x + 15, ay + 37, audio_is_enabled() ? "Sound ON" : "Muted",
             audio_is_enabled() ? OG_OK_GREEN : OG_TEXT_MUTED, &g_font_ui_bold);

    int snd_x = cx + cw - pad - 94;
    gfx_rounded_rect(snd_x, ay + 32, 82, 26, 6, acc_soft, 240);
    gfx_rounded_outline(snd_x, ay + 32, 82, 26, 6, acc);
    gfx_text(snd_x + 10, ay + 37, "Test Sound", OG_TEXT, &g_font_ui_bold);

    int py = ay + 86;
    gfx_text(cx + pad, py, "PRIVACY & NETWORK", acc_glow, &g_font_ui_bold);
    gfx_rounded_rect(cx + pad, py + 22, cw - pad * 2, 68, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(cx + pad, py + 22, cw - pad * 2, 68, 8, 0x24242E);
    gfx_text(cx + pad + 14, py + 32, "Default Policy : CAP_NONE (zero ambient authority)", OG_OK_GREEN, &g_font_ui_bold);
    gfx_text(cx + pad + 14, py + 50, "Telemetry      : Disabled (verified in /etc/nyx.conf)", OG_TEXT, &g_font_ui);
    gfx_text(cx + pad + 14, py + 68,
             net_is_up() ? "Network        : 10.0.2.15 (Intel E1000, CAP_NET gated)" :
                           "Network        : Offline",
             OG_TEXT_MUTED, &g_font_ui);

    int sy = py + 104;
    gfx_rounded_rect(cx + pad, sy, 128, 30, 7, acc_soft, 240);
    gfx_rounded_outline(cx + pad, sy, 128, 30, 7, acc);
    gfx_text(cx + pad + 24, sy + 7, "Save Config", OG_TEXT, &g_font_ui_bold);
    if (g_set_saved == 1) {
        gfx_text(cx + pad + 142, sy + 7, "Saved /etc/nyx.conf to ATA disk", OG_OK_GREEN, &g_font_ui_bold);
    } else if (g_set_saved == 2) {
        gfx_text(cx + pad + 142, sy + 7, "Saved /etc/nyx.conf (RAM only)", OG_TEXT_MUTED, &g_font_ui);
    }
}

static void settings_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    int cw = w->w - 2, pad = 18;
    int bw = (cw - pad * 2 - 20) / 3;

    /* Theme switcher buttons */
    if (ry >= pad + 24 && ry < pad + 58) {
        for (int i = 0; i < 3; i++) {
            int bx = pad + i * (bw + 10);
            if (rx >= bx && rx < bx + bw) {
                gfx_set_theme((og_theme_t)i);
                g_set_saved = 0;
                return;
            }
        }
    }

    int ay = pad + 78;
    if (ry >= ay + 32 && ry < ay + 58) {
        int tgl_x = cw - pad - 184;
        int snd_x = cw - pad - 94;
        if (rx >= tgl_x && rx < tgl_x + 82) {
            audio_set_enabled(!audio_is_enabled());
            g_set_saved = 0;
        } else if (rx >= snd_x && rx < snd_x + 82) {
            audio_startup_chord();
        }
        return;
    }

    int sy = ay + 86 + 104;
    if (rx >= pad && rx < pad + 128 && ry >= sy && ry < sy + 30) {
        settings_save_config();
    }
}

/* ==========================================================================
 * APP 7: About Nyx (v3.0 + CPUID + Hardware Readiness)
 * ========================================================================== */

static void draw_bar(int x, int y, int w, int h, uint64_t used, uint64_t total) {
    gfx_rounded_rect(x, y, w, h, h / 2, 0x1E1E28, 255);
    if (total == 0) return;
    int fill = (int)((used * (uint64_t)w) / total);
    if (fill < h && used > 0) fill = h;
    if (fill > w) fill = w;
    if (fill > 0) gfx_rounded_rect(x, y, fill, h, h / 2, og_accent_glow(), 255);
}

static void about_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    (void)ch;
    uint32_t acc_glow = og_accent_glow();
    const hw_info_t *hw = hw_probe_get_info();
    int pad = 22;

    gfx_text(cx + pad, cy + pad, "NYX", acc_glow, &g_font_display);
    gfx_text(cx + pad + 66, cy + pad + 2, "CrixxLabs / nyx v3.0", OG_TEXT, &g_font_ui_bold);
    gfx_text(cx + pad + 66, cy + pad + 18, "Isolated CR3 + libnyx + Obsidian Glass 2.0", OG_TEXT_MUTED, &g_font_ui);
    gfx_rect_alpha(cx + pad, cy + pad + 42, cw - pad * 2, 1, OG_BORDER_SUBTLE, 200);

    uint64_t k_kib = ((uint64_t)(__kernel_end - __kernel_start) + 1023) / 1024;
    int sy = cy + pad + 56;
    int vx = cx + pad + 120;

    gfx_text(cx + pad, sy, "Processor", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_clipped(vx, sy, cw - pad - vx + cx, hw->brand, OG_TEXT, &g_font_ui_bold);

    sy += 20;
    gfx_text(cx + pad, sy, "Kernel Image", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_dec(vx, sy, k_kib, OG_TEXT, &g_font_ui_bold);
    gfx_text(vx + 38, sy, "KiB (x86_64, Ring 0 + CR3-isolated Ring 3)", OG_TEXT_MUTED, &g_font_ui);

    sy += 20;
    gfx_text(cx + pad, sy, "Display", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_dec(vx, sy, (uint64_t)gfx_width(), OG_TEXT, &g_font_ui_bold);
    gfx_text(vx + 40, sy, "x", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_dec(vx + 52, sy, (uint64_t)gfx_height(), OG_TEXT, &g_font_ui_bold);
    gfx_text(vx + 86, sy, "@ 32bpp AA", OG_TEXT_MUTED, &g_font_ui);

    sy += 20;
    gfx_text(cx + pad, sy, "Storage", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(vx, sy, ata_is_present() ? ata_get_model() : "RAM-only NyxFS",
             OG_TEXT, &g_font_ui_bold);

    sy += 20;
    gfx_text(cx + pad, sy, "Network", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(vx, sy, net_is_up() ? "Intel E1000 (10.0.2.15, CAP_NET)" : "Offline",
             net_is_up() ? OG_OK_GREEN : OG_TEXT_MUTED, &g_font_ui_bold);

    sy += 20;
    gfx_text(cx + pad, sy, "Audio", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_clipped(vx, sy, cw - pad - vx + cx, audio_get_controller_name(), OG_TEXT, &g_font_ui);

    uint64_t pmm_used  = pmm_get_used_bytes();
    uint64_t pmm_total = pmm_get_total_bytes();
    sy += 30;
    gfx_text(cx + pad, sy, "Physical RAM", OG_TEXT, &g_font_ui_bold);
    gfx_text_dec(cx + cw - pad - 88, sy, pmm_used / (1024 * 1024), acc_glow, &g_font_ui_bold);
    gfx_text(cx + cw - pad - 60, sy, "/", OG_TEXT_DIM, &g_font_ui);
    gfx_text_dec(cx + cw - pad - 48, sy, pmm_total / (1024 * 1024), OG_TEXT_MUTED, &g_font_ui);
    gfx_text(cx + cw - pad - 20, sy, "MB", OG_TEXT_DIM, &g_font_ui);
    draw_bar(cx + pad, sy + 20, cw - pad * 2, 10, pmm_used, pmm_total);

    size_t heap_used  = heap_get_used_bytes();
    size_t heap_total = heap_get_total_bytes();
    sy += 40;
    gfx_text(cx + pad, sy, "Kernel Heap", OG_TEXT, &g_font_ui_bold);
    gfx_text_dec(cx + cw - pad - 88, sy, heap_used / 1024, acc_glow, &g_font_ui_bold);
    gfx_text(cx + cw - pad - 60, sy, "/", OG_TEXT_DIM, &g_font_ui);
    gfx_text_dec(cx + cw - pad - 48, sy, heap_total / 1024, OG_TEXT_MUTED, &g_font_ui);
    gfx_text(cx + cw - pad - 20, sy, "KB", OG_TEXT_DIM, &g_font_ui);
    draw_bar(cx + pad, sy + 20, cw - pad * 2, 10, heap_used, heap_total);
}

/* --------------------------------------------------------------------------
 * Create clean v3.0 boot desktop (centered Terminal open, 7 apps on Dock)
 * -------------------------------------------------------------------------- */

void apps_create_all(void) {
    term_clear();
    term_append_str("  Nyx OS v3.0 - Isolated CR3 | libnyx | Obsidian Glass 2.0\n");
    term_append_str("  Try: hwinfo | posix-info | exec /bin/sysstat.elf | curl http://example.com\n");
    term_append_str("  Keys: Alt+Tab, Ctrl+T Term, Ctrl+F Files, Ctrl+W Web, Ctrl+E Pad, Ctrl+Q Close\n\n");

    audit_clear();

    int sw = gfx_width();
    int sh = gfx_height();
    int term_w = 780, term_h = 460;
    int term_x = (sw - term_w) / 2;
    int term_y = (sh - term_h) / 2 - 14;

    /* Order matches 8-icon Dock: 0=Term,1=Files,2=Caps,3=Web,4=Pad,5=Calc,6=Set,7=About */
    win_t *w_term  = wm_create_window("Terminal", term_x, term_y, term_w, term_h,
                                      1, 460, 260, term_draw, 0, term_key, 0);
    win_t *w_files = wm_create_window("Files - NyxFS", 160, 110, 760, 430,
                                      1, 520, 280, files_draw, files_click, 0, 0);
    win_t *w_mon   = wm_create_window("Privacy & Tasks", 220, 92, 720, 474,
                                      0, 0, 0, monitor_draw, monitor_click, 0, 0);
    win_t *w_web   = wm_create_window("Nyx Web", 190, 96, 760, 480,
                                      1, 480, 280, web_draw, web_click, web_key, 0);
    win_t *w_pad   = wm_create_window("Nyx Pad", 280, 120, 620, 410,
                                      1, 420, 260, pad_draw, pad_click, pad_key, 0);
    win_t *w_calc  = wm_create_window("Nyx Calc", 492, 160, 296, 366,
                                      0, 0, 0, calc_draw, calc_click, 0, 0);
    win_t *w_set   = wm_create_window("Settings", 360, 126, 520, 396,
                                      0, 0, 0, settings_draw, settings_click, 0, 0);
    win_t *w_about = wm_create_window("About Nyx", 370, 130, 540, 376,
                                      0, 0, 0, about_draw, 0, 0, 0);

    if (w_files) w_files->visible = 0;
    if (w_mon)   w_mon->visible   = 0;
    if (w_web)   w_web->visible   = 0;
    if (w_pad)   w_pad->visible   = 0;
    if (w_calc)  w_calc->visible  = 0;
    if (w_set)   w_set->visible   = 0;
    if (w_about) w_about->visible = 0;

    if (w_term) wm_open_or_focus(w_term->id);
}
