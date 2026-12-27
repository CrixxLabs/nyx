#include "config.h"
#include "nyxfs.h"
#include "ata.h"
#include "caps.h"
#include "audio.h"

static nyx_config_t g_cfg;

static size_t c_strlen(const char *s) {
    size_t n = 0;
    while (s && s[n] != '\0') n++;
    return n;
}

static int c_streq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++; b++;
    }
    return (*a == '\0' && *b == '\0');
}

static void c_copy(char *dst, const char *src, size_t cap) {
    size_t i = 0;
    while (src && src[i] != '\0' && i + 1 < cap) { dst[i] = src[i]; i++; }
    if (cap > 0) dst[i] = '\0';
}

static void c_append(char *dst, size_t cap, size_t *pos, const char *s) {
    while (s && *s && *pos + 1 < cap) { dst[(*pos)++] = *s++; }
    if (cap > 0) dst[*pos] = '\0';
}

static int c_starts(const char *s, const char *p) {
    while (*p) {
        if (*s != *p) return 0;
        s++; p++;
    }
    return 1;
}

static void parse_line_value(const char *line, char *out, size_t cap) {
    size_t i = 0;
    while (line[i] != '\0' && line[i] != '\n' && line[i] != '\r' && i + 1 < cap) {
        out[i] = line[i]; i++;
    }
    out[i] = '\0';
}

void config_init_defaults(void) {
    c_copy(g_cfg.username, "user", sizeof(g_cfg.username));
    g_cfg.pin[0]           = '\0';
    g_cfg.profile          = PROFILE_STRICT;
    g_cfg.theme            = THEME_BLUE;
    g_cfg.style            = STYLE_LIGHT_GLASS;
    g_cfg.wallpaper        = WP_LIQUID_SKY;
    g_cfg.glass_intensity  = GLASS_BALANCED;
    g_cfg.corner_style     = CORNER_STANDARD;
    g_cfg.dock_size        = 1;
    g_cfg.dock_mag         = 1;
    g_cfg.sound_enabled    = 1;
    g_cfg.net_gate_enabled = 1;
    g_cfg.live_mode        = ata_is_present() ? 0 : 1;
    g_cfg.setup_done       = 0;
}

void config_load(void) {
    config_init_defaults();

    char buf[512];
    if (nyxfs_read("/etc/nyx.conf", buf, sizeof(buf)) > 0) {
        const char *p = buf;
        char val[64];
        while (*p != '\0') {
            if (c_starts(p, "ui_theme=")) {
                parse_line_value(p + 9, val, sizeof(val));
                if (c_starts(val, "in"))      g_cfg.theme = THEME_INDIGO;
                else if (c_starts(val, "pu")) g_cfg.theme = THEME_PURPLE;
                else if (c_starts(val, "pi") || c_starts(val, "cr")) g_cfg.theme = THEME_PINK;
                else if (c_starts(val, "te")) g_cfg.theme = THEME_TEAL;
                else if (c_starts(val, "em")) g_cfg.theme = THEME_EMERALD;
                else                          g_cfg.theme = THEME_BLUE;
            } else if (c_starts(p, "ui_style=")) {
                parse_line_value(p + 9, val, sizeof(val));
                g_cfg.style = c_starts(val, "dark") ? STYLE_DARK_OBSIDIAN : STYLE_LIGHT_GLASS;
            } else if (c_starts(p, "wallpaper=")) {
                parse_line_value(p + 10, val, sizeof(val));
                if (c_starts(val, "dusk") || c_starts(val, "grid"))        g_cfg.wallpaper = WP_SEQUOIA_DUSK;
                else if (c_starts(val, "aurora"))                          g_cfg.wallpaper = WP_OBSIDIAN_AURORA;
                else if (c_starts(val, "sage"))                            g_cfg.wallpaper = WP_SAGE_GLASS;
                else if (c_starts(val, "graphite") || c_starts(val, "ca")) g_cfg.wallpaper = WP_GRAPHITE_MINIMAL;
                else                                                       g_cfg.wallpaper = WP_LIQUID_SKY;
            } else if (c_starts(p, "glass=")) {
                parse_line_value(p + 6, val, sizeof(val));
                if (c_starts(val, "su"))      g_cfg.glass_intensity = GLASS_SUBTLE;
                else if (c_starts(val, "fr")) g_cfg.glass_intensity = GLASS_FROSTED;
                else                          g_cfg.glass_intensity = GLASS_BALANCED;
            } else if (c_starts(p, "corners=")) {
                parse_line_value(p + 8, val, sizeof(val));
                if (c_starts(val, "co"))      g_cfg.corner_style = CORNER_COMPACT;
                else if (c_starts(val, "ro")) g_cfg.corner_style = CORNER_ROUND;
                else                          g_cfg.corner_style = CORNER_STANDARD;
            } else if (c_starts(p, "dock_size=")) {
                parse_line_value(p + 10, val, sizeof(val));
                if (val[0] == '0')      g_cfg.dock_size = 0;
                else if (val[0] == '2') g_cfg.dock_size = 2;
                else                    g_cfg.dock_size = 1;
            } else if (c_starts(p, "dock_mag=")) {
                parse_line_value(p + 9, val, sizeof(val));
                g_cfg.dock_mag = (val[0] == '0') ? 0 : 1;
            } else if (c_starts(p, "sound=")) {
                parse_line_value(p + 6, val, sizeof(val));
                g_cfg.sound_enabled = (val[0] == 'd') ? 0 : 1;
            } else if (c_starts(p, "net_gate=")) {
                parse_line_value(p + 9, val, sizeof(val));
                g_cfg.net_gate_enabled = (val[0] == '0') ? 0 : 1;
            } else if (c_starts(p, "privacy_profile=")) {
                parse_line_value(p + 16, val, sizeof(val));
                if (c_starts(val, "balanced"))       g_cfg.profile = PROFILE_BALANCED;
                else if (c_starts(val, "developer")) g_cfg.profile = PROFILE_DEVELOPER;
                else                                 g_cfg.profile = PROFILE_STRICT;
            }
            while (*p != '\0' && *p != '\n') p++;
            if (*p == '\n') p++;
        }
    }

    if (nyxfs_read("/etc/user.conf", buf, sizeof(buf)) > 0) {
        const char *p = buf;
        char val[64];
        while (*p != '\0') {
            if (c_starts(p, "username=")) {
                parse_line_value(p + 9, val, sizeof(val));
                if (val[0] != '\0') c_copy(g_cfg.username, val, sizeof(g_cfg.username));
            } else if (c_starts(p, "pin=")) {
                parse_line_value(p + 4, val, sizeof(val));
                c_copy(g_cfg.pin, val, sizeof(g_cfg.pin));
            }
            while (*p != '\0' && *p != '\n') p++;
            if (*p == '\n') p++;
        }
    }

    if (nyxfs_read("/etc/nyx.setup_done", buf, sizeof(buf)) >= 0) {
        g_cfg.setup_done = 1;
    }

    gfx_set_style(g_cfg.style);
    gfx_set_theme(g_cfg.theme);
    gfx_set_wallpaper(g_cfg.wallpaper);
    gfx_set_glass_intensity(g_cfg.glass_intensity);
    gfx_set_corner_style(g_cfg.corner_style);
    audio_set_enabled(g_cfg.sound_enabled);
}

int config_save(int sync_to_disk) {
    g_cfg.theme           = gfx_get_theme();
    g_cfg.style           = gfx_get_style();
    g_cfg.wallpaper       = gfx_get_wallpaper();
    g_cfg.glass_intensity = gfx_get_glass_intensity();
    g_cfg.corner_style    = gfx_get_corner_style();
    g_cfg.sound_enabled   = audio_is_enabled();

    char cfg[480];
    size_t pos = 0;
    cfg[0] = '\0';
    c_append(cfg, sizeof(cfg), &pos, "# Nyx OS v4.2 Policy & Liquid Glass Config\n");
    c_append(cfg, sizeof(cfg), &pos, "telemetry=disabled\n");
    c_append(cfg, sizeof(cfg), &pos, "ambient_authority=false\n");
    c_append(cfg, sizeof(cfg), &pos, "privacy_profile=");
    c_append(cfg, sizeof(cfg), &pos, config_profile_name(g_cfg.profile));
    c_append(cfg, sizeof(cfg), &pos, "\ndefault_caps=");
    c_append(cfg, sizeof(cfg), &pos, config_profile_caps_label(g_cfg.profile));
    c_append(cfg, sizeof(cfg), &pos, "\nui_theme=");
    c_append(cfg, sizeof(cfg), &pos, gfx_theme_name(g_cfg.theme));
    c_append(cfg, sizeof(cfg), &pos, "\nui_style=");
    c_append(cfg, sizeof(cfg), &pos, gfx_style_name(g_cfg.style));
    c_append(cfg, sizeof(cfg), &pos, "\nwallpaper=");
    c_append(cfg, sizeof(cfg), &pos, gfx_wallpaper_name(g_cfg.wallpaper));
    c_append(cfg, sizeof(cfg), &pos, "\nglass=");
    c_append(cfg, sizeof(cfg), &pos,
             g_cfg.glass_intensity == GLASS_SUBTLE ? "subtle" :
             (g_cfg.glass_intensity == GLASS_FROSTED ? "frosted" : "balanced"));
    c_append(cfg, sizeof(cfg), &pos, "\ncorners=");
    c_append(cfg, sizeof(cfg), &pos,
             g_cfg.corner_style == CORNER_COMPACT ? "compact" :
             (g_cfg.corner_style == CORNER_ROUND ? "round" : "standard"));
    c_append(cfg, sizeof(cfg), &pos, "\ndock_size=");
    c_append(cfg, sizeof(cfg), &pos, g_cfg.dock_size == 0 ? "0" : (g_cfg.dock_size == 2 ? "2" : "1"));
    c_append(cfg, sizeof(cfg), &pos, "\ndock_mag=");
    c_append(cfg, sizeof(cfg), &pos, g_cfg.dock_mag ? "1" : "0");
    c_append(cfg, sizeof(cfg), &pos, "\nsound=");
    c_append(cfg, sizeof(cfg), &pos, g_cfg.sound_enabled ? "enabled\n" : "disabled\n");
    c_append(cfg, sizeof(cfg), &pos, "net_gate=");
    c_append(cfg, sizeof(cfg), &pos, g_cfg.net_gate_enabled ? "1\n" : "0\n");

    int ok = (nyxfs_write("/etc/nyx.conf", cfg, pos) == 0);

    char ucfg[128];
    size_t up = 0;
    ucfg[0] = '\0';
    c_append(ucfg, sizeof(ucfg), &up, "username=");
    c_append(ucfg, sizeof(ucfg), &up, (g_cfg.username[0] != '\0') ? g_cfg.username : "user");
    c_append(ucfg, sizeof(ucfg), &up, "\npin=");
    c_append(ucfg, sizeof(ucfg), &up, g_cfg.pin);
    c_append(ucfg, sizeof(ucfg), &up, "\n");
    ok &= (nyxfs_write("/etc/user.conf", ucfg, up) == 0);

    if (sync_to_disk && !g_cfg.live_mode && ata_is_present()) {
        return (ok && nyxfs_sync() == 0) ? 1 : -1;
    }
    return ok ? 2 : -1;
}

int config_mark_setup_done(int sync_to_disk) {
    static const char marker[] = "setup=done\nversion=v4.2\n";
    g_cfg.setup_done = 1;
    int ok = (nyxfs_write("/etc/nyx.setup_done", marker, c_strlen(marker)) == 0);
    int save_rc = config_save(sync_to_disk);
    if (!ok) return -1;
    return save_rc;
}

nyx_config_t *config_get(void) { return &g_cfg; }
int config_is_setup_done(void) { return g_cfg.setup_done; }
int config_has_pin(void)       { return (g_cfg.pin[0] != '\0') ? 1 : 0; }

int config_verify_pin(const char *attempt) {
    if (!config_has_pin()) return 1;
    return c_streq(g_cfg.pin, attempt);
}

uint64_t config_default_user_caps(void) {
    switch (g_cfg.profile) {
        case PROFILE_BALANCED:  return CAP_FS_READ;
        case PROFILE_DEVELOPER: return CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ;
        default:                return CAP_NONE;
    }
}

const char *config_profile_name(nyx_privacy_profile_t p) {
    switch (p) {
        case PROFILE_BALANCED:  return "balanced";
        case PROFILE_DEVELOPER: return "developer";
        default:                return "strict";
    }
}

const char *config_profile_caps_label(nyx_privacy_profile_t p) {
    switch (p) {
        case PROFILE_BALANCED:  return "CAP_FS_READ";
        case PROFILE_DEVELOPER: return "CAP_CONSOLE|CAP_CLOCK|CAP_FS_READ";
        default:                return "CAP_NONE";
    }
}
