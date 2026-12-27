#ifndef NYX_CONFIG_H
#define NYX_CONFIG_H

#include <stdint.h>
#include "compositor.h"

#define NYX_USER_MAX 24
#define NYX_PIN_MAX  24

typedef enum {
    PROFILE_STRICT    = 0, /* default_caps=CAP_NONE */
    PROFILE_BALANCED  = 1, /* CAP_FS_READ */
    PROFILE_DEVELOPER = 2  /* CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ */
} nyx_privacy_profile_t;

typedef struct nyx_config {
    char                  username[NYX_USER_MAX];
    char                  pin[NYX_PIN_MAX];
    nyx_privacy_profile_t profile;
    og_theme_t            theme;
    og_style_t            style;
    og_wallpaper_t        wallpaper;
    og_glass_t            glass_intensity;
    og_corner_t           corner_style;
    int                   dock_size;       /* 0=Small, 1=Medium, 2=Large */
    int                   dock_mag;        /* 0=Off, 1=On */
    int                   sound_enabled;
    int                   net_gate_enabled;
    int                   live_mode;
    int                   setup_done;
} nyx_config_t;

void config_init_defaults(void);
void config_load(void);
int  config_save(int sync_to_disk);
int  config_mark_setup_done(int sync_to_disk);

nyx_config_t *config_get(void);
int config_is_setup_done(void);
int config_has_pin(void);
int config_verify_pin(const char *attempt);
uint64_t config_default_user_caps(void);
const char *config_profile_name(nyx_privacy_profile_t p);
const char *config_profile_caps_label(nyx_privacy_profile_t p);

#endif /* NYX_CONFIG_H */
