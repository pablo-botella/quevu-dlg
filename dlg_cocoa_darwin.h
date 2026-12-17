/* dlg_cocoa_darwin.h - what the two files of dlg for macOS share. */
#ifndef DLG_COCOA_DARWIN_H
#define DLG_COCOA_DARWIN_H

#import <Cocoa/Cocoa.h>

#include "dlg.h"

/* Memory. Without any left the program ends. */
void *dlg_realloc(void *p, size_t size);
char *dlg_copy(const char *s);

/* A text of the program; empty if it is not UTF-8. */
NSString *dlg_str(const char *s);

/*
 * Runs a picker until the user is done, starting at the path given. What
 * it returns is the paths of dlg_pick: null if the user canceled.
 */
char *dlg_run_picker(int kind, int multi, const char *title, const char *all_files, char **patterns, int npatterns,
                     const char *start);

#endif /* DLG_COCOA_DARWIN_H */
