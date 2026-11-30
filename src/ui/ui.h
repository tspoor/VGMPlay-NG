/* ui.h - text-mode user interface: file browser and now-playing view. */
#ifndef VGM_UI_UI_H
#define VGM_UI_UI_H

/* start_dir: directory to browse first, NULL = current directory.
 * Returns the program exit code. */
int ui_run(const char *start_dir);

#endif
