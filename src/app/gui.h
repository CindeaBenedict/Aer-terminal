#ifndef NT_GUI_H
#define NT_GUI_H
/* Run the windowed terminal. cmd: argv to run instead of the configured shell, or NULL. */
int nt_gui_main(const char *const *cmd);
#endif
