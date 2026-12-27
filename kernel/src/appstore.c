#include "appstore.h"
#include "compositor.h"
#include "icons.h"
#include "nyxfs.h"
#include "ata.h"
#include "config.h"
#include "apps.h"

#define STORE_CONF_PATH "/etc/appstore.conf"

static int g_store_cat = 0;
static int g_store_inited = 0;

static store_item_t g_items[] = {
    { "term",    "Terminal",      "Native Nyx shell & pipes",       "4.2", "built-in", "FS",    "CAP_ADMIN",    STORE_CAT_DEVELOPER,    1, 0,  0,                           1 },
    { "files",   "Files",         "Hierarchical NyxFS v2 browser",  "4.2", "built-in", "FS",    "CAP_FS_RW",    STORE_CAT_PRODUCTIVITY, 1, 1,  0,                           1 },
    { "caps",    "Privacy & Caps","Live CR3 tasks & audit log",     "4.2", "built-in", "FS",    "CAP_ADMIN",    STORE_CAT_SECURITY,     1, 2,  0,                           1 },
    { "web",     "Nyx Web",       "HTTP/1.0 minimalist browser",    "4.2", "built-in", "NET",   "CAP_NET",      STORE_CAT_PRODUCTIVITY, 1, 3,  0,                           1 },
    { "pad",     "Nyx Pad",       "Persistent text & code editor",  "4.2", "built-in", "FS",    "CAP_FS_RW",    STORE_CAT_PRODUCTIVITY, 1, 4,  0,                           1 },
    { "vault",   "Nyx Vault",     "ChaCha20 + HMAC secret store",   "4.2", "built-in", "FS",    "CAP_FS_RW",    STORE_CAT_SECURITY,     1, 12, 0,                           1 },
    { "backup",  "Nyx Backup",    "Snapshot /etc configs safely",   "4.2", "built-in", "FS",    "CAP_FS_RW",    STORE_CAT_SECURITY,     1, 14, 0,                           1 },
    { "sysstat", "SysStat",       "Ring 3 CR3 & uptime inspector",  "1.0", "9.5 KB",   "FS",    "CAP_FS_READ",  STORE_CAT_DEVELOPER,    0, -1, "exec /bin/sysstat.elf",     1 },
    { "nyxcat",  "NyxCat",        "Ring 3 config file reader",      "1.0", "9.3 KB",   "FS",    "CAP_FS_READ",  STORE_CAT_PRODUCTIVITY, 0, -1, "exec /bin/nyxcat.elf",      1 },
    { "mallory", "Mallory Audit", "Hostile Ring 3 security probe",  "4.1", "11 KB",    "LOCAL", "CAP_CONSOLE",  STORE_CAT_SECURITY,     0, -1, "mallory vault",             0 },
    { "hellosdk","Hello SDK",     "libnyx sample Ring 3 ELF64",     "1.0", "9.6 KB",   "FS",    "CAP_FS_READ",  STORE_CAT_DEVELOPER,    0, -1, "exec /bin/hello.elf",       0 },
    { "hexpeek", "Hex Peek",      "Raw file & hex byte inspector",  "1.0", "built-in", "FS",    "CAP_FS_READ",  STORE_CAT_DEVELOPER,    0, 13, 0,                           0 },
    { "netbench","Net Bench",     "Quick DNS & gateway ping test",  "1.0", "built-in", "NET",   "CAP_NET",      STORE_CAT_DEVELOPER,    0, -1, "ping 10.0.2.2",             0 },
};

static const int g_item_count = (int)(sizeof(g_items) / sizeof(g_items[0]));

static int s_streq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return (*a == '\0' && *b == '\0');
}

static void s_append(char *dst, size_t cap, size_t *pos, const char *s) {
    while (s && *s && *pos + 1 < cap) dst[(*pos)++] = *s++;
    dst[*pos] = '\0';
}

static void save_state(void) {
    char buf[256];
    size_t pos = 0;
    buf[0] = '\0';
    for (int i = 0; i < g_item_count; i++) {
        if (!g_items[i].builtin && g_items[i].installed) {
            s_append(buf, sizeof(buf), &pos, g_items[i].id);
            s_append(buf, sizeof(buf), &pos, "\n");
        }
    }
    (void)nyxfs_write(STORE_CONF_PATH, buf, pos);
    if (!config_get()->live_mode && ata_is_present()) {
        (void)nyxfs_sync();
    }
}

void appstore_init(void) {
    if (g_store_inited) return;
    g_store_inited = 1;

    char buf[256];
    int64_t got = nyxfs_read(STORE_CONF_PATH, buf, sizeof(buf));
    if (got <= 0) return;

    for (int i = 0; i < g_item_count; i++) {
        if (!g_items[i].builtin) g_items[i].installed = 0;
    }

    const char *p = buf;
    while (*p) {
        char id[24];
        size_t n = 0;
        while (*p && *p != '\n' && *p != '\r' && n + 1 < sizeof(id)) id[n++] = *p++;
        id[n] = '\0';
        while (*p == '\n' || *p == '\r') p++;
        if (n == 0) continue;
        for (int i = 0; i < g_item_count; i++) {
            if (!g_items[i].builtin && s_streq(g_items[i].id, id)) {
                g_items[i].installed = 1;
            }
        }
    }
}

int appstore_count(void) { return g_item_count; }

const store_item_t *appstore_get(int idx) {
    if (idx < 0 || idx >= g_item_count) return 0;
    return &g_items[idx];
}

int appstore_is_installed(const char *id) {
    for (int i = 0; i < g_item_count; i++) {
        if (s_streq(g_items[i].id, id)) return g_items[i].installed;
    }
    return 0;
}

int appstore_install(const char *id) {
    for (int i = 0; i < g_item_count; i++) {
        if (s_streq(g_items[i].id, id)) {
            g_items[i].installed = 1;
            save_state();
            return 0;
        }
    }
    return -1;
}

int appstore_remove(const char *id) {
    for (int i = 0; i < g_item_count; i++) {
        if (s_streq(g_items[i].id, id) && !g_items[i].builtin) {
            g_items[i].installed = 0;
            save_state();
            return 0;
        }
    }
    return -1;
}

void appstore_launch_item(const store_item_t *item) {
    if (!item) return;
    if (item->win_id >= 0) {
        wm_open_or_focus(item->win_id);
    } else if (item->term_cmd) {
        apps_run_in_term(item->term_cmd);
    }
}

static int item_matches_cat(const store_item_t *it, int cat) {
    if (cat == STORE_CAT_DISCOVER)  return 1;
    if (cat == STORE_CAT_INSTALLED) return it->installed;
    return ((int)it->category == cat);
}

static uint32_t tier_color(const char *tier) {
    int lt = gfx_is_light();
    if (s_streq(tier, "NET"))   return lt ? 0xE11D48 : 0xFB7185;
    if (s_streq(tier, "FS"))    return lt ? 0x0284C7 : 0x38BDF8;
    return lt ? 0x059669 : 0x34D399;
}

void appstore_draw(win_t *w, int cx, int cy, int cw, int ch) {
    (void)w;
    appstore_init();
    uint32_t acc = og_accent();
    int lt = gfx_is_light();
    int pad = 14, side_w = 166;
    int body_h = ch - pad * 2;
    int r_sm = gfx_radius(9);

    /* Main unified window surface */
    gfx_rect(cx, cy, cw, ch, og_window_bg());

    /* Left Glass Sidebar */
    gfx_rounded_rect(cx + pad, cy + pad, side_w, body_h, r_sm, og_pane_bg(), 255);
    gfx_rounded_outline(cx + pad, cy + pad, side_w, body_h, r_sm, og_border_col());

    static const char *const cats[5] = { "Discover", "Productivity", "Security", "Developer", "Installed" };
    for (int i = 0; i < 5; i++) {
        int ty = cy + pad + 12 + i * 38;
        int sel = (g_store_cat == i);
        if (sel) {
            gfx_rounded_rect(cx + pad + 8, ty, side_w - 16, 30, 7, og_accent_soft_ui(), 245);
        }
        uint32_t ic = sel ? acc : og_ink_muted();
        int ix = cx + pad + 24, iy = ty + 15;
        if (i == 0)      icon_star(ix, iy, ic);
        else if (i == 1) icon_file(ix, iy, ic);
        else if (i == 2) icon_shield(ix, iy, ic);
        else if (i == 3) icon_terminal(ix, iy, ic);
        else             icon_check(ix, iy, ic);
        gfx_text(cx + pad + 40, ty + 8, cats[i], sel ? og_ink() : og_ink_muted(),
                 sel ? &g_font_ui_bold : &g_font_ui);
    }

    gfx_text_clipped(cx + pad + 14, cy + pad + body_h - 38, side_w - 24, "Local Curated Store", og_ink_dim(), &g_font_ui);
    gfx_text_clipped(cx + pad + 14, cy + pad + body_h - 22, side_w - 24, "Zero cloud / offline", og_ink_dim(), &g_font_mono);

    /* Right Catalog Pane */
    int rx = cx + pad + side_w + 14;
    int rw = cw - pad * 2 - side_w - 14;
    gfx_text(rx, cy + pad + 4, cats[g_store_cat], og_ink(), &g_font_display);
    gfx_text(rx + 2, cy + pad + 32, "Honest permissions shown before install (no fake reviews or cloud downloads).",
             og_ink_muted(), &g_font_ui);

    int card_w = (rw - 12) / 2;
    int card_h = 84;
    int grid_y = cy + pad + 56;
    int shown = 0;

    for (int i = 0; i < g_item_count && shown < 8; i++) {
        const store_item_t *it = &g_items[i];
        if (!item_matches_cat(it, g_store_cat)) continue;
        int col = shown % 2, row = shown / 2;
        int bx = rx + col * (card_w + 12);
        int by = grid_y + row * (card_h + 10);
        if (by + card_h > cy + ch - pad) break;

        uint32_t tc = tier_color(it->cap_tier);
        gfx_rounded_rect(bx, by, card_w, card_h, r_sm, og_pane_bg(), 255);
        gfx_rounded_outline(bx, by, card_w, card_h, r_sm, og_border_col());

        /* Icon squircle */
        gfx_rounded_rect(bx + 12, by + 14, 34, 34, 8, tc, lt ? 34 : 50);
        if (s_streq(it->cap_tier, "NET"))   icon_net(bx + 29, by + 31, tc, 1);
        else if (s_streq(it->cap_tier, "FS")) icon_store(bx + 29, by + 31, tc);
        else icon_shield(bx + 29, by + 31, tc);

        gfx_text_clipped(bx + 54, by + 12, card_w - 134, it->name, og_ink(), &g_font_ui_bold);
        gfx_text_clipped(bx + 54, by + 31, card_w - 134, it->summary, og_ink_muted(), &g_font_ui);

        /* Capability badge + version/size */
        gfx_circle_aa(bx + 18, by + 64, 3, tc, 255);
        gfx_text(bx + 26, by + 57, it->cap_tier, tc, &g_font_mono);
        gfx_text(bx + 76, by + 57, it->size_label, og_ink_dim(), &g_font_mono);

        /* Action button: Get / Open (+ Remove for optional installed items) */
        int btn_x = bx + card_w - 70;
        int btn_y = by + 14;
        if (!it->installed) {
            gfx_rounded_rect(btn_x, btn_y, 58, 24, 12, acc, 255);
            gfx_text(btn_x + 17, btn_y + 5, "Get", 0xFFFFFF, &g_font_ui_bold);
        } else {
            gfx_rounded_rect(btn_x, btn_y, 58, 24, 12, og_accent_soft_ui(), 255);
            gfx_text(btn_x + 12, btn_y + 5, "Open", acc, &g_font_ui_bold);
            if (!it->builtin) {
                gfx_rounded_rect(btn_x - 10, by + 50, 66, 22, 11, og_tile_bg(), 255);
                gfx_rounded_outline(btn_x - 10, by + 50, 66, 22, 11, og_border_col());
                int rw_lbl = gfx_text_measure("Remove", &g_font_ui);
                gfx_text(btn_x - 10 + (66 - rw_lbl) / 2, by + 54, "Remove", og_ink_muted(), &g_font_ui);
            }
        }
        shown++;
    }
}

void appstore_click(win_t *w, int rx, int ry, int button) {
    (void)button;
    appstore_init();
    int cw = w->w - 2;
    int pad = 14, side_w = 166;

    if (rx >= pad && rx < pad + side_w) {
        for (int i = 0; i < 5; i++) {
            int ty = pad + 12 + i * 38;
            if (ry >= ty && ry < ty + 30) { g_store_cat = i; return; }
        }
        return;
    }

    int ox = pad + side_w + 14;
    int rw = cw - pad * 2 - side_w - 14;
    int card_w = (rw - 12) / 2;
    int card_h = 84;
    int grid_y = pad + 56;
    int shown = 0;

    for (int i = 0; i < g_item_count && shown < 8; i++) {
        store_item_t *it = &g_items[i];
        if (!item_matches_cat(it, g_store_cat)) continue;
        int col = shown % 2, row = shown / 2;
        int bx = ox + col * (card_w + 12);
        int by = grid_y + row * (card_h + 10);

        int btn_x = bx + card_w - 70;
        int btn_y = by + 14;
        if (rx >= btn_x && rx < btn_x + 58 && ry >= btn_y && ry < btn_y + 24) {
            if (!it->installed) {
                (void)appstore_install(it->id);
            } else {
                appstore_launch_item(it);
            }
            return;
        }
        if (it->installed && !it->builtin &&
            rx >= btn_x - 10 && rx < btn_x + 56 && ry >= by + 50 && ry < by + 72) {
            (void)appstore_remove(it->id);
            return;
        }
        shown++;
    }
}
