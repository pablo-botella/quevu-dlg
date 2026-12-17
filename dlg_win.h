/* dlg_win.h - what the two C files for Windows share. */
#ifndef DLG_WIN_H
#define DLG_WIN_H

#include <windows.h>

#include "dlg.h"

/* Memory, zeroed the first time. Without any left the program ends. */
void *dlg_alloc(size_t size);
void *dlg_realloc(void *p, size_t size);

/* Between UTF-8 and the text of Windows. Both are to be freed. */
WCHAR *dlg_widen(const char *s);
char  *dlg_narrow(const WCHAR *w);

/*
 * Runs a picker of the system on top of the window, starting at the path
 * given, if any. Returns the error of the system if there was one. paths
 * is as in dlg_pick: null also if the user canceled, which is no error.
 */
HRESULT dlg_run_picker(HWND window, int kind, int multi, const WCHAR *title, const WCHAR *all_files, WCHAR **patterns,
                       int npatterns, const WCHAR *start, char **paths);

#endif /* DLG_WIN_H */
