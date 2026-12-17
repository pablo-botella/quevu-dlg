//go:build cgo && !quevu_nogui

/* dlg for macOS: the pickers. See dlg.h. */
#include <fnmatch.h>
#include <stdlib.h>
#include <string.h>

#include "dlg_cocoa_darwin.h"

void *dlg_realloc(void *p, size_t size)
{
    p = realloc(p, size ? size : 1);
    if (!p)
        abort();
    return p;
}

char *dlg_copy(const char *s)
{
    size_t n = strlen(s) + 1;
    return memcpy(dlg_realloc(NULL, n), s, n);
}

NSString *dlg_str(const char *s)
{
    NSString *t = [NSString stringWithUTF8String:s];
    return t ? t : @"";
}

/* Says which files can be chosen, and hears the list of types. */
@interface DLGFilter : NSObject <NSOpenSavePanelDelegate> {
  @public
    char       **patterns;
    int          npatterns;
    BOOL         all;
    NSSavePanel *panel;
}
@end

@implementation DLGFilter
- (BOOL)panel:(id)sender shouldEnableURL:(NSURL *)url
{
    NSNumber   *dir = nil;
    const char *name = [[url lastPathComponent] UTF8String];
    int         i;
    (void)sender;
    if (all || !name)
        return YES;
    [url getResourceValue:&dir forKey:NSURLIsDirectoryKey error:NULL];
    if ([dir boolValue])
        return YES;
    for (i = 0; i < npatterns; i++)
        /* *.* asks for everything, with a dot or without. */
        if (strcmp(patterns[i], "*.*") == 0 || fnmatch(patterns[i], name, FNM_CASEFOLD) == 0)
            return YES;
    return NO;
}

- (void)typeChosen:(NSPopUpButton *)list
{
    all = [list indexOfSelectedItem] == 1;
    [panel validateVisibleColumns];
}
@end

/* The list of types, to go under the files. */
static NSView *type_list(DLGFilter *filter, const char *all_files)
{
    NSMutableArray *names = [NSMutableArray array];
    NSPopUpButton  *list = [[[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO] autorelease];
    NSView         *box = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 320, 44)] autorelease];
    int             i;

    for (i = 0; i < filter->npatterns; i++)
        [names addObject:dlg_str(filter->patterns[i])];
    [[list menu] addItemWithTitle:[names componentsJoinedByString:@", "] action:NULL keyEquivalent:@""];
    [[list menu] addItemWithTitle:dlg_str(all_files) action:NULL keyEquivalent:@""];
    [list selectItemAtIndex:0];
    [list setTarget:filter];
    [list setAction:@selector(typeChosen:)];
    [list setFrame:NSMakeRect(20, 9, 280, 26)];
    [list setAutoresizingMask:NSViewWidthSizable];
    [box addSubview:list];
    return box;
}

/*
 * Starts a picker at the nearest folder that exists on the way to a path,
 * with the name of a file to write in its place. A relative path counts
 * from where the program is.
 */
static void start_at(NSSavePanel *panel, int kind, const char *start)
{
    NSFileManager *files = [NSFileManager defaultManager];
    NSString      *path = dlg_str(start), *name = nil;
    BOOL           dir = NO;

    if (![path length])
        return;
    if (![path isAbsolutePath])
        path = [[files currentDirectoryPath] stringByAppendingPathComponent:path];
    if (![files fileExistsAtPath:path isDirectory:&dir] || !dir)
        name = [path lastPathComponent];
    while (![path isEqualToString:@"/"] && (![files fileExistsAtPath:path isDirectory:&dir] || !dir))
        path = [path stringByDeletingLastPathComponent];
    [panel setDirectoryURL:[NSURL fileURLWithPath:path isDirectory:YES]];
    if (name && kind == DLG_SAVE)
        [panel setNameFieldStringValue:name];
}

/* The extension of the first pattern, with its dot, or null if it is not just that. */
static const char *extension(char **patterns, int n)
{
    const char *p = n ? patterns[0] : "";
    return p[0] == '*' && p[1] == '.' && p[2] && !strpbrk(p + 2, "*?.[") ? p + 1 : NULL;
}

/* Adds a path to a list of them, as dlg_pick wants it. */
static char *add_path(char *paths, size_t *used, NSString *path)
{
    const char *s = [path UTF8String];
    size_t      n = strlen(s) + 1;
    paths = dlg_realloc(paths, *used + n + 1);
    memcpy(paths + *used, s, n);
    *used += n;
    paths[*used] = 0;
    return paths;
}

static NSSavePanel *new_panel(int kind, int multi, const char *title, const char *all_files, DLGFilter *filter)
{
    NSSavePanel *panel = kind == DLG_SAVE ? [NSSavePanel savePanel] : [NSOpenPanel openPanel];

    if (title[0]) {
        [panel setTitle:dlg_str(title)];
        /* The panels of today have no bar to show the title on. */
        [panel setMessage:dlg_str(title)];
    }
    [panel setCanCreateDirectories:kind != DLG_FILE];
    if (kind != DLG_SAVE) {
        NSOpenPanel *open = (NSOpenPanel *)panel;
        [open setCanChooseFiles:kind == DLG_FILE];
        [open setCanChooseDirectories:kind == DLG_FOLDER];
        [open setAllowsMultipleSelection:multi != 0];
        if (kind == DLG_FILE && filter->npatterns) {
            [open setDelegate:filter];
            [open setAccessoryView:type_list(filter, all_files)];
            [open setAccessoryViewDisclosed:YES];
        }
    }
    filter->panel = panel;
    return panel;
}

char *dlg_run_picker(int kind, int multi, const char *title, const char *all_files, char **patterns, int npatterns,
                     const char *start)
{
    const char *ext = extension(patterns, npatterns);
    char       *from = dlg_copy(start), *paths = NULL;
    size_t      used = 0;
    BOOL        asks = YES;

    while (asks) {
        asks = NO;
        @autoreleasepool {
            DLGFilter   *filter = [[[DLGFilter alloc] init] autorelease];
            NSSavePanel *panel;

            filter->patterns = patterns;
            filter->npatterns = npatterns;
            panel = new_panel(kind, multi, title, all_files, filter);
            start_at(panel, kind, from);
            if ([panel runModal] == NSModalResponseOK) {
                if (kind != DLG_SAVE) {
                    for (NSURL *url in [(NSOpenPanel *)panel URLs])
                        paths = add_path(paths, &used, [url path]);
                } else {
                    NSString *path = [[panel URL] path];
                    if (ext && [[path lastPathComponent] rangeOfString:@"."].location == NSNotFound) {
                        path = [path stringByAppendingString:dlg_str(ext)];
                        /* Nobody has asked the user about a file with that
                         * name: it is left in the picker for them to say. */
                        asks = [[NSFileManager defaultManager] fileExistsAtPath:path];
                    }
                    if (asks) {
                        free(from);
                        from = dlg_copy([path UTF8String]);
                    } else {
                        paths = add_path(paths, &used, path);
                    }
                }
            }
            [panel setDelegate:nil];
        }
    }
    free(from);
    return paths;
}

static void call_pick(void *ctx, void *window)
{
    dlg_pick *p = ctx;
    (void)window;
    p->paths = dlg_run_picker(p->kind, p->multi, p->title, p->all_files, p->patterns, p->npatterns, "");
}

void *dlg_pick_fn(void)
{
    return (void *)call_pick;
}
