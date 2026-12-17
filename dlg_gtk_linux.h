/*
 * dlg_gtk_linux.h - what the two C files for Linux share: the way GTK is
 * reached, and the pickers.
 *
 * GTK is not linked in: it is loaded when it is first needed, as the
 * window does, so a program that carries this still starts on a machine
 * that has none. Every function of it, and of what comes with it, is
 * called through the table below, as G(f)(arguments). One that is not in
 * the list does not compile: run dlg_gtk_syms.sh after adding a call.
 */
#ifndef DLG_GTK_LINUX_H
#define DLG_GTK_LINUX_H

/* Casts as plain casts: the checked ones call into GLib directly. */
#define G_DISABLE_CAST_CHECKS
#include <gtk/gtk.h>

#include "dlg.h"
#include "dlg_gtk_syms_linux.h"

typedef struct dlg_gtk_table {
#define X(f) __typeof__(&f) f;
    DLG_GTK_SYMS(X)
#undef X
} dlg_gtk_table;

extern dlg_gtk_table dlg_g;

#define G(f) (*dlg_g.f)

/* Connects a handler to a signal of an object. */
#define SIGNAL(obj, name, fn, data) G(g_signal_connect_data)((obj), (name), G_CALLBACK(fn), (data), NULL, (GConnectFlags)0)

/* Loads GTK if it has not been. Returns 1 if every function was found. */
int dlg_gtk_load(void);

/* Memory, zeroed the first time. Without any left the program ends. */
void *dlg_alloc(size_t size);
void *dlg_realloc(void *p, size_t size);
char *dlg_copy(const char *s);

/*
 * Runs a picker on top of the window, starting at the path given, if any.
 * Returns 0 if there was none to show. paths is as in dlg_pick: null also
 * if the user canceled.
 */
int dlg_run_picker(GtkWindow *window, int kind, int multi, const char *title, const char *all_files, char **patterns,
                   int npatterns, const char *start, char **paths);

#endif /* DLG_GTK_LINUX_H */
