#ifndef NYX_APPSTORE_H
#define NYX_APPSTORE_H

#include "wm.h"

#define STORE_MAX_ITEMS 16

typedef enum {
    STORE_CAT_DISCOVER = 0,
    STORE_CAT_PRODUCTIVITY,
    STORE_CAT_SECURITY,
    STORE_CAT_DEVELOPER,
    STORE_CAT_INSTALLED
} store_cat_t;

typedef struct store_item {
    const char *id;
    const char *name;
    const char *summary;
    const char *version;
    const char *size_label;
    const char *cap_tier;     /* "LOCAL", "FS", "NET" */
    const char *cap_detail;
    store_cat_t category;
    int         builtin;      /* 1 = core app (always installed) */
    int         win_id;       /* >= 0 opens native window */
    const char *term_cmd;     /* non-NULL runs in Terminal */
    int         installed;
} store_item_t;

void appstore_init(void);
int  appstore_count(void);
const store_item_t *appstore_get(int idx);
int  appstore_is_installed(const char *id);
int  appstore_install(const char *id);
int  appstore_remove(const char *id);
void appstore_launch_item(const store_item_t *item);

/* Native window handlers for Nyx App Store */
void appstore_draw(win_t *w, int cx, int cy, int cw, int ch);
void appstore_click(win_t *w, int rx, int ry, int button);

#endif /* NYX_APPSTORE_H */
