//go:build cgo && !android && !quevu_nogui

/* dlg for Linux: the way to GTK, and the pickers. See dlg.h. */
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

#include "dlg_gtk_linux.h"
#include "quevu_guest.h"

/* ---- reaching GTK ---- */

dlg_gtk_table dlg_g;

int dlg_gtk_load(void)
{
    static const char *const names[] = {"libgtk-3.so.0", "libgtk-3.so"};
    static int               loaded; /* 0: not tried; 1: there; -1: not there */

    void  *lib = NULL;
    size_t i;

    if (loaded)
        return loaded > 0;
    loaded = -1;
    for (i = 0; i < sizeof names / sizeof names[0] && !lib; i++)
        lib = dlopen(names[i], RTLD_NOW | RTLD_GLOBAL);
    if (!lib)
        return 0;
    /* A name is looked for in everything the library brings along too. */
#define X(f)                                       \
    dlg_g.f = (__typeof__(dlg_g.f))dlsym(lib, #f); \
    if (!dlg_g.f)                                  \
        return 0;
    DLG_GTK_SYMS(X)
#undef X
    loaded = 1;
    return 1;
}

/* ---- memory ---- */

static void *sure(void *p)
{
    if (!p)
        abort();
    return p;
}

void *dlg_alloc(size_t size)
{
    return sure(calloc(1, size ? size : 1));
}

void *dlg_realloc(void *p, size_t size)
{
    return sure(realloc(p, size ? size : 1));
}

char *dlg_copy(const char *s)
{
    size_t n = strlen(s) + 1;
    return memcpy(dlg_alloc(n), s, n);
}

/* ---- the pickers ---- */

/*
 * Starts a picker at the nearest folder that exists on the way to a path.
 * If the path is not a folder itself, a file that exists is chosen, and
 * the name of one to write is written down. A relative path counts from
 * where the program is.
 */
static void start_at(GtkFileChooser *c, int kind, const char *start)
{
    char *full, *cut, *name = NULL;

    if (!start || !start[0])
        return;
    if (start[0] == '/') {
        full = dlg_copy(start);
    } else {
        char *here = G(g_get_current_dir)();
        full = dlg_alloc(strlen(here) + strlen(start) + 2);
        strcpy(full, here);
        strcat(full, "/");
        strcat(full, start);
        G(g_free)(here);
    }
    if (kind == DLG_FILE && G(g_file_test)(full, G_FILE_TEST_IS_REGULAR)) {
        G(gtk_file_chooser_set_filename)(c, full);
        free(full);
        return;
    }
    if (!G(g_file_test)(full, G_FILE_TEST_IS_DIR) && (cut = strrchr(full, '/')) != NULL && cut[1])
        name = dlg_copy(cut + 1);
    while (!G(g_file_test)(full, G_FILE_TEST_IS_DIR) && (cut = strrchr(full, '/')) != NULL)
        cut[cut == full] = 0; /* the root keeps its slash */
    G(gtk_file_chooser_set_current_folder)(c, full);
    if (name && kind == DLG_SAVE)
        G(gtk_file_chooser_set_current_name)(c, name);
    free(name);
    free(full);
}

/* The extension of the first pattern, with its dot, or null if it is not just that. */
static const char *extension(char **patterns, int n)
{
    const char *p = n ? patterns[0] : "";
    return p[0] == '*' && p[1] == '.' && p[2] && !strpbrk(p + 2, "*?.[") ? p + 1 : NULL;
}

/*
 * A pattern that takes a letter in both cases: *.db finds A.DB, as in
 * other systems. Only plain letters are looked at.
 */
static char *either_case(const char *pattern)
{
    char *out = dlg_alloc(strlen(pattern) * 4 + 1), *p = out;
    int   listed = strchr(pattern, '[') != NULL; /* the pattern has lists of its own */
    for (; *pattern; pattern++) {
        char low = *pattern | 0x20;
        if (!listed && low >= 'a' && low <= 'z') {
            *p++ = '[';
            *p++ = low;
            *p++ = (char)(low & ~0x20);
            *p++ = ']';
        } else {
            *p++ = *pattern;
        }
    }
    return out;
}

static void add_filters(GtkFileChooser *c, const char *all_files, char **patterns, int n)
{
    GtkFileFilter *some = G(gtk_file_filter_new)(), *all = G(gtk_file_filter_new)();
    size_t         size = 1;
    char          *shown;
    int            i;

    for (i = 0; i < n; i++)
        size += strlen(patterns[i]) + 2;
    shown = dlg_alloc(size);
    for (i = 0; i < n; i++) {
        char *p = either_case(patterns[i]);
        strcat(strcat(shown, i ? ", " : ""), patterns[i]);
        /* *.* asks for everything, with a dot or without. */
        G(gtk_file_filter_add_pattern)(some, strcmp(patterns[i], "*.*") ? p : "*");
        free(p);
    }
    G(gtk_file_filter_set_name)(some, shown);
    G(gtk_file_filter_set_name)(all, all_files);
    G(gtk_file_filter_add_pattern)(all, "*");
    G(gtk_file_chooser_add_filter)(c, some);
    G(gtk_file_chooser_add_filter)(c, all);
    G(gtk_file_chooser_set_filter)(c, some);
    free(shown);
}

/* The paths chosen, as dlg_pick wants them. */
static char *chosen(GtkFileChooser *c)
{
    GSList *list = G(gtk_file_chooser_get_filenames)(c), *at;
    char   *paths = NULL;
    size_t  used = 0;

    for (at = list; at; at = at->next) {
        size_t n = strlen(at->data) + 1;
        paths = dlg_realloc(paths, used + n + 1);
        memcpy(paths + used, at->data, n);
        used += n;
        paths[used] = 0;
        G(g_free)(at->data);
    }
    G(g_slist_free)(list);
    return paths;
}

/*
 * Gives a file to write the extension it lacks. Returns 0 if there is one
 * with that name: nobody has asked the user about it yet, so it is left
 * in the picker for them to say.
 */
static int complete(GtkFileChooser *c, char **path, const char *ext)
{
    char *name = strrchr(*path, '/');
    char *full;

    name = name ? name + 1 : *path;
    if (!ext || strchr(name, '.'))
        return 1;
    full = dlg_alloc(strlen(*path) + strlen(ext) + 2); /* it ends as a list */
    strcat(strcpy(full, *path), ext);
    if (G(g_file_test)(full, G_FILE_TEST_EXISTS)) {
        G(gtk_file_chooser_set_current_name)(c, strrchr(full, '/') + 1);
        free(full);
        return 0;
    }
    free(*path);
    *path = full;
    return 1;
}

int dlg_run_picker(GtkWindow *window, int kind, int multi, const char *title, const char *all_files, char **patterns,
                   int npatterns, const char *start, char **paths)
{
    GtkFileChooserNative *d;
    GtkFileChooser       *c;
    GdkWindow            *gdk = G(gtk_widget_get_window)((GtkWidget *)window);
    int                   there;

    *paths = NULL;
    /* A window that is put away cannot have a dialog on top. */
    there = gdk && G(gtk_widget_get_visible)((GtkWidget *)window) &&
            !(G(gdk_window_get_state)(gdk) & GDK_WINDOW_STATE_ICONIFIED);
    /* The words of its buttons are the ones of the system. */
    d = G(gtk_file_chooser_native_new)(title[0] ? title : NULL, there ? window : NULL,
                                       kind == DLG_SAVE     ? GTK_FILE_CHOOSER_ACTION_SAVE
                                       : kind == DLG_FOLDER ? GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER
                                                            : GTK_FILE_CHOOSER_ACTION_OPEN,
                                       NULL, NULL);
    if (!d)
        return 0;
    c = (GtkFileChooser *)d;
    G(gtk_native_dialog_set_modal)((GtkNativeDialog *)d, TRUE);
    G(gtk_file_chooser_set_local_only)(c, TRUE);
    G(gtk_file_chooser_set_select_multiple)(c, multi);
    G(gtk_file_chooser_set_do_overwrite_confirmation)(c, TRUE);
    if (npatterns && kind != DLG_FOLDER)
        add_filters(c, all_files, patterns, npatterns);
    start_at(c, kind, start);

    while (G(gtk_native_dialog_run)((GtkNativeDialog *)d) == GTK_RESPONSE_ACCEPT) {
        *paths = chosen(c);
        if (kind != DLG_SAVE || !*paths || complete(c, paths, extension(patterns, npatterns)))
            break;
        free(*paths);
        *paths = NULL;
    }
    G(gtk_native_dialog_destroy)((GtkNativeDialog *)d);
    G(g_object_unref)(d);
    return 1;
}

static void call_pick(void *ctx, void *window)
{
    dlg_pick *p = ctx;
    if (dlg_gtk_load())
        dlg_run_picker(window, p->kind, p->multi, p->title, p->all_files, p->patterns, p->npatterns, NULL, &p->paths);
}

void *dlg_pick_fn(void)
{
    return (void *)call_pick;
}
