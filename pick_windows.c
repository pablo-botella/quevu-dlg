//go:build cgo

/* dlg for Windows: the pickers of files and folders. See dlg.h. */
#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include <stdlib.h>
#include <string.h>

#include "dlg_win.h"

/* ---- memory and text ---- */

void *dlg_alloc(size_t size)
{
    void *p = calloc(1, size ? size : 1);
    if (!p)
        abort();
    return p;
}

void *dlg_realloc(void *p, size_t size)
{
    p = realloc(p, size);
    if (!p)
        abort();
    return p;
}

WCHAR *dlg_widen(const char *s)
{
    int    n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    WCHAR *w = dlg_alloc((size_t)(n + 1) * sizeof *w);
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

char *dlg_narrow(const WCHAR *w)
{
    int   n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = dlg_alloc((size_t)n + 1);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

/* ---- the pickers ---- */

static int is_folder(const WCHAR *path)
{
    DWORD attr = GetFileAttributesW(path);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

/*
 * The nearest folder that exists on the way to a path. If the path is not
 * a folder itself, its last part goes in name. A relative path counts from
 * where the program is.
 */
static IShellItem *place_of(const WCHAR *start, WCHAR **name)
{
    IShellItem *item = NULL;
    WCHAR      *full, *cut;
    DWORD       n;

    *name = NULL;
    if (!start || !start[0] || !(n = GetFullPathNameW(start, 0, NULL, NULL)))
        return NULL;
    full = dlg_alloc((size_t)(n + 1) * sizeof *full);
    GetFullPathNameW(start, n + 1, full, NULL);
    if (!is_folder(full) && (cut = wcsrchr(full, L'\\')) != NULL && cut[1]) {
        *name = dlg_alloc((size_t)(lstrlenW(cut + 1) + 1) * sizeof **name);
        lstrcpyW(*name, cut + 1);
    }
    while (!is_folder(full)) {
        if (!(cut = wcsrchr(full, L'\\'))) {
            free(full);
            return NULL;
        }
        /* The root of a drive is a folder only with its slash. */
        if (cut[1] && cut > full && cut[-1] == L':')
            cut[1] = 0;
        else
            cut[0] = 0;
    }
    if (FAILED(SHCreateItemFromParsingName(full, NULL, &IID_IShellItem, (void **)&item)))
        item = NULL;
    free(full);
    return item;
}

/* The extension of the first pattern, or null if it is not just that. */
static const WCHAR *extension(WCHAR **patterns, int n)
{
    const WCHAR *p = n ? patterns[0] : L"";
    return p[0] == L'*' && p[1] == L'.' && p[2] && !wcspbrk(p + 2, L"*?.") ? p + 2 : NULL;
}

/* All the patterns in one text, with something between them. */
static WCHAR *join(WCHAR **patterns, int n, const WCHAR *between)
{
    size_t size = 1;
    int    i;
    WCHAR *out;
    for (i = 0; i < n; i++)
        size += (size_t)lstrlenW(patterns[i]) + (size_t)lstrlenW(between);
    out = dlg_alloc(size * sizeof *out);
    for (i = 0; i < n; i++) {
        if (i)
            lstrcatW(out, between);
        lstrcatW(out, patterns[i]);
    }
    return out;
}

/* Adds the path of an item to a list of paths, and lets the item go. */
static void add_path(IShellItem *item, char **paths, size_t *used)
{
    WCHAR *w = NULL;
    char  *s;
    size_t n;
    if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &w))) {
        s = dlg_narrow(w);
        CoTaskMemFree(w);
        n = strlen(s) + 1;
        *paths = dlg_realloc(*paths, *used + n + 1);
        memcpy(*paths + *used, s, n);
        *used += n;
        (*paths)[*used] = 0;
        free(s);
    }
    IShellItem_Release(item);
}

/* What the user picked, when there may be several. */
static HRESULT all_paths(IFileDialog *d, char **paths)
{
    IFileOpenDialog *od = NULL;
    IShellItemArray *all = NULL;
    IShellItem      *item;
    size_t           used = 0;
    DWORD            i, n = 0;
    HRESULT          hr = IFileDialog_QueryInterface(d, &IID_IFileOpenDialog, (void **)&od);

    if (FAILED(hr))
        return hr;
    hr = IFileOpenDialog_GetResults(od, &all);
    if (SUCCEEDED(hr)) {
        IShellItemArray_GetCount(all, &n);
        for (i = 0; i < n; i++)
            if (SUCCEEDED(IShellItemArray_GetItemAt(all, i, &item)))
                add_path(item, paths, &used);
        IShellItemArray_Release(all);
    }
    IFileOpenDialog_Release(od);
    return hr;
}

HRESULT dlg_run_picker(HWND window, int kind, int multi, const WCHAR *title, const WCHAR *all_files, WCHAR **patterns,
                       int npatterns, const WCHAR *start, char **paths)
{
    IFileDialog *d = NULL;
    IShellItem  *item;
    WCHAR       *name = NULL, *shown = NULL, *filter = NULL;
    DWORD        opt = 0;
    size_t       used = 0;
    HRESULT      hr;

    *paths = NULL;
    hr = CoCreateInstance(kind == DLG_SAVE ? &CLSID_FileSaveDialog : &CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                          &IID_IFileDialog, (void **)&d);
    if (FAILED(hr))
        return hr;

    IFileDialog_GetOptions(d, &opt);
    /* The program stays in its own folder, whatever the user visits. */
    opt |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST;
    if (kind == DLG_FOLDER)
        opt |= FOS_PICKFOLDERS;
    else if (kind == DLG_FILE)
        opt |= FOS_FILEMUSTEXIST;
    else
        opt |= FOS_OVERWRITEPROMPT;
    if (multi)
        opt |= FOS_ALLOWMULTISELECT;
    IFileDialog_SetOptions(d, opt);

    if (title[0])
        IFileDialog_SetTitle(d, title);
    if (npatterns && kind != DLG_FOLDER) {
        COMDLG_FILTERSPEC spec[2];
        const WCHAR      *ext = extension(patterns, npatterns);
        shown = join(patterns, npatterns, L", ");
        filter = join(patterns, npatterns, L";");
        spec[0].pszName = shown, spec[0].pszSpec = filter;
        spec[1].pszName = all_files, spec[1].pszSpec = L"*.*";
        IFileDialog_SetFileTypes(d, 2, spec);
        if (ext)
            IFileDialog_SetDefaultExtension(d, ext);
    }
    item = place_of(start, &name);
    if (item) {
        IFileDialog_SetFolder(d, item);
        IShellItem_Release(item);
        if (name && kind != DLG_FOLDER)
            IFileDialog_SetFileName(d, name);
    }

    /* A window that is put away cannot have a dialog on top. */
    hr = IFileDialog_Show(d, IsWindowVisible(window) && !IsIconic(window) ? window : NULL);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        hr = S_OK;
    } else if (SUCCEEDED(hr) && multi) {
        hr = all_paths(d, paths);
    } else if (SUCCEEDED(hr)) {
        hr = IFileDialog_GetResult(d, &item);
        if (SUCCEEDED(hr))
            add_path(item, paths, &used);
    }
    free(name);
    free(shown);
    free(filter);
    IFileDialog_Release(d);
    return hr;
}

static void call_pick(void *ctx, void *window)
{
    dlg_pick *p = ctx;
    WCHAR    *title = dlg_widen(p->title), *all = dlg_widen(p->all_files);
    WCHAR   **patterns = dlg_alloc((size_t)p->npatterns * sizeof *patterns);
    int       i;
    for (i = 0; i < p->npatterns; i++)
        patterns[i] = dlg_widen(p->patterns[i]);
    dlg_run_picker(window, p->kind, p->multi, title, all, patterns, p->npatterns, NULL, &p->paths);
    for (i = 0; i < p->npatterns; i++)
        free(patterns[i]);
    free(patterns);
    free(title);
    free(all);
}

void *dlg_pick_fn(void)
{
    return (void *)call_pick;
}
