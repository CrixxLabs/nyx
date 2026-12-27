#ifndef NYX_APPS_H
#define NYX_APPS_H

void apps_create_all(void);
void apps_open_in_pad(const char *path);
void apps_open_files_dir(const char *dir_path);
void apps_open_in_viewer(const char *path);
void apps_open_settings_tab(int tab);
void apps_run_in_term(const char *cmd);

/* Adaptive menu bar actions (0=File New, 1=File Save, 2=Edit Clear) */
void apps_menu_action(int win_id, int action);

#endif /* NYX_APPS_H */
