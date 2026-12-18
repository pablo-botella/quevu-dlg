//go:build cgo && !quevu_nogui

/*
 * dlg for macOS: the form, with Cocoa. See dlg.h.
 *
 * A form is a view that is laid out by hand inside one that scrolls:
 * labels in the first column, what is filled in, in the second. The code
 * counts its references by hand, as the one of the window does.
 */
#include <stdlib.h>
#include <string.h>

#include "dlg_cocoa_darwin.h"
#include "quevu_guest.h"

enum { PAD = 16, GAP = 8, COLUMN = 12, LABEL_MAX = 260, FIELD_MAX = 480, FIELD_MIN = 160, NUMBER = 140, BUTTON = 88 };

/* Wide and high enough for any text. */
static const CGFloat FAR = 100000;

@class DLGEar;

typedef struct field {
    int          kind;
    char        *label, *value;
    char       **options;
    int          noptions;
    int          wrap;  /* the label takes the lines it needs */
    int          lines; /* of a memo or a view, the fewest to show */
    NSTextField *title; /* the label, or the text of a note */
    NSView      *ctl;   /* what has the keyboard */
    NSView      *box;   /* what takes the place: ctl, or what scrolls it */
    NSButton    *browse;
} field;

struct dlg_form {
    quevu_guest guest;
    char       *ok, *cancel, *browse, *all_files; /* cancel is null with one button */
    field      *fields;
    int         nfields;

    /* The thread of the window. */
    NSWindow     *window;
    NSScrollView *root;
    NSView       *page;
    NSTextField  *message;
    NSButton     *ok_btn, *cancel_btn; /* no cancel_btn with one button */
    DLGEar       *ear;
    NSView       *last; /* the control that had the keyboard */
    int           busy; /* an event is being attended to */

    const quevu_site *site;
};

/* ---- the form, before the window ---- */

dlg_form *dlg_form_new(const char *ok, const char *cancel, const char *browse, const char *all_files)
{
    dlg_form *f = dlg_realloc(NULL, sizeof *f);
    memset(f, 0, sizeof *f);
    f->ok = dlg_copy(ok);
    f->cancel = cancel ? dlg_copy(cancel) : NULL;
    f->browse = dlg_copy(browse);
    f->all_files = dlg_copy(all_files);
    return f;
}

void dlg_form_add(dlg_form *f, int kind, const char *label, const char *value)
{
    field *d;
    f->fields = dlg_realloc(f->fields, (size_t)(f->nfields + 1) * sizeof *f->fields);
    d = &f->fields[f->nfields++];
    memset(d, 0, sizeof *d);
    d->kind = kind;
    d->label = dlg_copy(label);
    d->value = dlg_copy(value);
}

void dlg_form_option(dlg_form *f, const char *text)
{
    field *d = &f->fields[f->nfields - 1];
    d->options = dlg_realloc(d->options, (size_t)(d->noptions + 1) * sizeof *d->options);
    d->options[d->noptions++] = dlg_copy(text);
}

void dlg_form_wrap(dlg_form *f)
{
    f->fields[f->nfields - 1].wrap = 1;
}

void dlg_form_lines(dlg_form *f, int lines)
{
    f->fields[f->nfields - 1].lines = lines;
}

void dlg_form_free(dlg_form *f)
{
    int i, k;
    for (i = 0; i < f->nfields; i++) {
        field *d = &f->fields[i];
        for (k = 0; k < d->noptions; k++)
            free(d->options[k]);
        free(d->options);
        free(d->label);
        free(d->value);
    }
    free(f->fields);
    free(f->ok);
    free(f->cancel);
    free(f->browse);
    free(f->all_files);
    free(f);
}

/* ---- events ---- */

/* What a field holds, to be freed. What has no value gives an empty text. */
static char *value_of(const field *d)
{
    const char *s = "";
    switch (d->kind) {
    case DLG_NOTE:
    case DLG_VIEW:
        break;
    case DLG_CHECK:
        s = [(NSButton *)d->ctl state] == NSControlStateValueOn ? "true" : "false";
        break;
    case DLG_LIST: {
        NSInteger at = [(NSPopUpButton *)d->ctl indexOfSelectedItem];
        if (at >= 0 && at < d->noptions)
            s = d->options[at];
        break;
    }
    case DLG_MEMO:
        s = [[(NSTextView *)d->ctl string] UTF8String];
        break;
    default:
        s = [[(NSTextField *)d->ctl stringValue] UTF8String];
        break;
    }
    return dlg_copy(s ? s : "");
}

/*
 * Sends an event to the program, which attends to one at a time: until it
 * is done with it, what the user does is dropped. After OK that is when
 * the form complains, and after the button of a field, when its picker is
 * closed. After an OK that is good, or Cancel, it is never: the tab goes.
 */
static void emit(dlg_form *f, uint32_t ev)
{
    char    *all = NULL;
    uint32_t len = 0;
    int      i;

    if (f->busy)
        return;
    f->busy = 1;
    for (i = 0; ev == DLG_OK && i < f->nfields; i++) {
        char    *s = value_of(&f->fields[i]);
        uint32_t n = (uint32_t)strlen(s) + 1;
        all = dlg_realloc(all, len + n);
        memcpy(all + len, s, n);
        len += n;
        free(s);
    }
    f->site->emit(f->site->host, ev, all, len);
    free(all);
}

/*
 * The control with the keyboard, or nil if it is not in the form. What
 * has it while a text field is written in is an editor the window lends
 * to the field.
 */
static NSView *with_keyboard(dlg_form *f)
{
    id r = [f->window firstResponder];
    if ([r isKindOfClass:[NSTextView class]] && [(NSTextView *)r isFieldEditor])
        r = [(NSTextView *)r delegate];
    return [r isKindOfClass:[NSView class]] && [(NSView *)r isDescendantOf:f->root] ? r : nil;
}

/* Hears the buttons, and where the keyboard goes. */
@interface DLGEar : NSObject {
  @public
    dlg_form *form;
}
@end

@implementation DLGEar
- (void)ok:(id)sender
{
    (void)sender;
    emit(form, DLG_OK);
}

- (void)cancel:(id)sender
{
    (void)sender;
    emit(form, DLG_CANCEL);
}

- (void)browse:(NSButton *)sender
{
    emit(form, DLG_BROWSE + (uint32_t)[sender tag]);
}

/* The form follows the keyboard, and remembers where it was for when its
 * tab is back. */
- (void)observeValueForKeyPath:(NSString *)path
                      ofObject:(id)object
                        change:(NSDictionary *)change
                       context:(void *)context
{
    NSView *v = with_keyboard(form), *seen;
    (void)path;
    (void)object;
    (void)change;
    (void)context;
    if (!v || v == form->last)
        return;
    form->last = v;
    seen = [v isKindOfClass:[NSTextView class]] ? (NSView *)[v enclosingScrollView] : v;
    [form->page scrollRectToVisible:NSInsetRect([seen frame], 0, -GAP)];
}
@end

/* ---- the views ---- */

/* The page of the form, whose y grows downwards. */
@interface DLGPage : NSView
@end

@implementation DLGPage
- (BOOL)isFlipped
{
    return YES;
}

/* The keyboard stays in the form when no control of it takes it. */
- (BOOL)acceptsFirstResponder
{
    return YES;
}
@end

/* What scrolls a memo. With no more text that way, the wheel is for the form. */
@interface DLGScroll : NSScrollView
@end

@implementation DLGScroll
- (void)scrollWheel:(NSEvent *)ev
{
    NSRect  seen = [[self contentView] bounds];
    CGFloat high = [[self documentView] frame].size.height, dy = [ev scrollingDeltaY];
    if ((dy > 0 && NSMinY(seen) <= 0) || (dy < 0 && NSMaxY(seen) >= high))
        [[self nextResponder] scrollWheel:ev];
    else
        [super scrollWheel:ev];
}
@end

static NSTextField *new_label(const char *text, int wrap)
{
    NSTextField *l = [[NSTextField alloc] initWithFrame:NSZeroRect];
    [l setStringValue:dlg_str(text)];
    [l setBezeled:NO];
    [l setDrawsBackground:NO];
    [l setEditable:NO];
    [l setSelectable:NO];
    [l setTextColor:[NSColor labelColor]];
    if (wrap) {
        [[l cell] setWraps:YES];
        [[l cell] setLineBreakMode:NSLineBreakByWordWrapping];
    } else {
        [[l cell] setUsesSingleLineMode:YES];
        [[l cell] setLineBreakMode:NSLineBreakByTruncatingTail];
    }
    return l;
}

static NSButton *new_button(dlg_form *f, const char *text, SEL does)
{
    NSButton *b = [[NSButton alloc] initWithFrame:NSZeroRect];
    [b setTitle:dlg_str(text)];
    [b setBezelStyle:NSBezelStyleRounded];
    [b setTarget:f->ear];
    [b setAction:does];
    return b;
}

/* How much place a control wants for itself within a width. */
static NSSize wanted(NSView *c, CGFloat width)
{
    NSSize s = [[(NSControl *)c cell] cellSizeForBounds:NSMakeRect(0, 0, width, FAR)];
    return NSMakeSize(ceil(s.width), ceil(s.height));
}

static void new_memo(field *d)
{
    DLGScroll  *scroll = [[DLGScroll alloc] initWithFrame:NSMakeRect(0, 0, FIELD_MIN, 60)];
    NSSize      size = [scroll contentSize];
    NSTextView *t = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, size.width, size.height)];

    [scroll setBorderType:NSBezelBorder];
    [scroll setHasVerticalScroller:YES];
    [scroll setAutohidesScrollers:YES];
    [t setVerticallyResizable:YES];
    [t setHorizontallyResizable:NO];
    [t setMinSize:NSMakeSize(0, 0)];
    [t setMaxSize:NSMakeSize(1e7, 1e7)];
    [t setAutoresizingMask:NSViewWidthSizable];
    [[t textContainer] setContainerSize:NSMakeSize(size.width, 1e7)];
    [[t textContainer] setWidthTracksTextView:YES];
    [t setTextContainerInset:NSMakeSize(1, 4)];
    [t setRichText:NO];
    [t setFont:[NSFont systemFontOfSize:[NSFont systemFontSize]]];
    [t setTextColor:[NSColor textColor]];
    /* The text is the one that was typed, not one the system likes better. */
    [t setAutomaticQuoteSubstitutionEnabled:NO];
    [t setAutomaticDashSubstitutionEnabled:NO];
    [t setAutomaticTextReplacementEnabled:NO];
    [t setAutomaticSpellingCorrectionEnabled:NO];
    [t setAllowsUndo:YES];
    [t setString:dlg_str(d->value)];
    [t setEditable:d->kind == DLG_MEMO];
    [t setSelectable:YES];
    [t setSelectedRange:NSMakeRange(0, 0)];
    [scroll setDocumentView:t];
    d->ctl = t;
    d->box = scroll;
}

static NSView *new_check(const field *d)
{
    NSButton *b = [[NSButton alloc] initWithFrame:NSZeroRect];
    [b setButtonType:NSButtonTypeSwitch];
    [b setTitle:dlg_str(d->label)];
    [b setState:strcmp(d->value, "true") ? NSControlStateValueOff : NSControlStateValueOn];
    [[b cell] setWraps:d->wrap != 0];
    [[b cell] setLineBreakMode:d->wrap ? NSLineBreakByWordWrapping : NSLineBreakByTruncatingTail];
    return b;
}

static NSView *new_list(const field *d)
{
    NSPopUpButton *p = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    int            k;
    /* By way of the menu: the button itself drops what is repeated. */
    for (k = 0; k < d->noptions; k++)
        [[p menu] addItemWithTitle:dlg_str(d->options[k]) action:NULL keyEquivalent:@""];
    [p selectItemAtIndex:-1];
    for (k = 0; k < d->noptions; k++)
        if (strcmp(d->options[k], d->value) == 0)
            [p selectItemAtIndex:k];
    return p;
}

static NSView *new_text(const field *d)
{
    Class        kind = d->kind == DLG_PASSWORD ? [NSSecureTextField class] : [NSTextField class];
    NSTextField *t = [[kind alloc] initWithFrame:NSZeroRect];
    [t setStringValue:dlg_str(d->value)];
    [[t cell] setUsesSingleLineMode:YES];
    [[t cell] setScrollable:YES];
    return t;
}

static void new_field(dlg_form *f, int i)
{
    field *d = &f->fields[i];

    if (d->kind == DLG_NOTE) {
        d->title = new_label(d->label, 1);
        [f->page addSubview:d->title];
        return;
    }
    if (d->kind != DLG_CHECK && d->label[0]) {
        d->title = new_label(d->label, d->wrap);
        [f->page addSubview:d->title];
    }
    if (d->kind == DLG_MEMO || d->kind == DLG_VIEW)
        new_memo(d);
    else
        d->ctl = d->box = d->kind == DLG_CHECK ? new_check(d) : d->kind == DLG_LIST ? new_list(d) : new_text(d);
    [f->page addSubview:d->box];
    if (d->kind >= DLG_FILE) {
        d->browse = new_button(f, f->browse, @selector(browse:));
        [d->browse setTag:i];
        [f->page addSubview:d->browse];
    }
    /* What is read aloud for the field is its label. */
    [d->ctl setAccessibilityLabel:dlg_str(d->label)];
}

/* ---- the layout ---- */

/* The fewest points a memo takes. */
static CGFloat memo_height(const field *d)
{
    NSTextView *t = (NSTextView *)d->ctl;
    return ceil([[t layoutManager] defaultLineHeightForFont:[t font]]) * d->lines + 12;
}

/*
 * Puts everything in its place, with so much more height for each memo,
 * and returns the height of it all.
 */
static CGFloat place(dlg_form *f, CGFloat width, CGFloat spare)
{
    CGFloat labels = 0, left, wide, across, y = PAD, row, line, b;
    int     i;

    for (i = 0; i < f->nfields; i++) {
        field *d = &f->fields[i];
        if (d->kind != DLG_NOTE && d->title)
            labels = MAX(labels, wanted(d->title, FAR).width);
    }
    labels = MIN(labels, LABEL_MAX);
    left = PAD + (labels > 0 ? labels + COLUMN : 0);
    wide = MAX(FIELD_MIN, MIN(FIELD_MAX, width - left - PAD));
    across = MAX(FIELD_MIN, MIN(LABEL_MAX + FIELD_MAX, width - 2 * PAD));
    row = MAX(22, wanted(f->ok_btn, FAR).height);
    line = ceil([[NSFont systemFontOfSize:[NSFont systemFontSize]] boundingRectForFont].size.height);
    line = MIN(line, 17);

    for (i = 0; i < f->nfields; i++) {
        field  *d = &f->fields[i];
        CGFloat high = row, w = wide;

        switch (d->kind) {
        case DLG_NOTE:
            high = wanted(d->title, across).height;
            [d->title setFrame:NSMakeRect(PAD, y, across, high)];
            y += high + GAP;
            continue;
        case DLG_MEMO:
        case DLG_VIEW:
            high = memo_height(d) + spare;
            w = MAX(FIELD_MIN, width - left - PAD);
            break;
        case DLG_CHECK:
            if (d->wrap)
                high = MAX(row, wanted(d->ctl, wide).height);
            w = MIN(wide, wanted(d->ctl, FAR).width + 4);
            break;
        case DLG_NUMBER:
            w = MIN(wide, NUMBER);
            break;
        default:
            break;
        }
        if (d->browse) {
            b = MAX(BUTTON, wanted(d->browse, FAR).width + 8);
            w -= b + GAP;
            [d->browse setFrame:NSMakeRect(left + w + GAP, y, b, row)];
        }
        [d->box setFrame:NSMakeRect(left, y, w, high)];
        if (d->title) {
            CGFloat text = wanted(d->title, d->wrap ? labels : FAR).height;
            /* Its first line is level with the field. */
            [d->title setFrame:NSMakeRect(PAD, y + floor((row - line) / 2), labels, text)];
            high = MAX(high, text + floor((row - line) / 2));
        }
        y += high + GAP;
    }
    if (![f->message isHidden]) {
        CGFloat high = wanted(f->message, across).height;
        [f->message setFrame:NSMakeRect(PAD, y, across, high)];
        y += high + GAP;
    }
    y += GAP;
    b = wanted(f->ok_btn, FAR).width;
    if (f->cancel_btn)
        b = MAX(b, wanted(f->cancel_btn, FAR).width);
    b = MAX(BUTTON, b + 8);
    [f->ok_btn setFrame:NSMakeRect(left, y, b, row)];
    if (f->cancel_btn)
        [f->cancel_btn setFrame:NSMakeRect(left + b + GAP, y, b, row)];
    return y + row + PAD;
}

/*
 * Memos and views share the height nobody else needs. When there is not
 * enough for all, the form scrolls.
 */
static void layout(dlg_form *f)
{
    NSSize  size = [f->root contentSize];
    CGFloat high = place(f, size.width, 0);
    int     i, memos = 0;

    for (i = 0; i < f->nfields; i++)
        memos += f->fields[i].kind == DLG_MEMO || f->fields[i].kind == DLG_VIEW;
    if (memos && high < size.height)
        high = place(f, size.width, floor((size.height - high) / memos));
    [f->page setFrame:NSMakeRect(0, 0, size.width, MAX(high, size.height))];
}

/* Tab goes through the controls in the order they are seen. */
static void chain(dlg_form *f)
{
    NSMutableArray *all = [NSMutableArray array];
    NSUInteger      k, n;
    int             i;

    for (i = 0; i < f->nfields; i++) {
        if (f->fields[i].ctl)
            [all addObject:f->fields[i].ctl];
        if (f->fields[i].browse)
            [all addObject:f->fields[i].browse];
    }
    [all addObject:f->ok_btn];
    if (f->cancel_btn)
        [all addObject:f->cancel_btn];
    n = [all count];
    for (k = 0; k < n; k++)
        [(NSView *)[all objectAtIndex:k] setNextKeyView:[all objectAtIndex:(k + 1) % n]];
}

/* ---- the guest ---- */

static int32_t guest_create(void *ctx, const quevu_site *site)
{
    dlg_form *f = ctx;
    NSView   *parent = site->parent;
    int       i;

    /* A window too old to hear what the user does. */
    if (site->size < offsetof(quevu_site, emit) + sizeof site->emit)
        return -1;
    f->site = site;
    f->window = site->window;
    f->ear = [[DLGEar alloc] init];
    f->ear->form = f;

    f->root = [[NSScrollView alloc] initWithFrame:[parent bounds]];
    [f->root setBorderType:NSNoBorder];
    [f->root setDrawsBackground:NO];
    [f->root setHasVerticalScroller:YES];
    [f->root setAutohidesScrollers:YES];
    f->page = [[DLGPage alloc] initWithFrame:[parent bounds]];

    for (i = 0; i < f->nfields; i++)
        new_field(f, i);
    f->message = new_label("", 1);
    [f->message setTextColor:[NSColor systemRedColor]];
    [f->message setHidden:YES];
    [f->page addSubview:f->message];
    f->ok_btn = new_button(f, f->ok, @selector(ok:));
    /* It looks like the one that Enter presses. */
    [f->ok_btn setKeyEquivalent:@"\r"];
    [f->page addSubview:f->ok_btn];
    if (f->cancel) {
        f->cancel_btn = new_button(f, f->cancel, @selector(cancel:));
        [f->page addSubview:f->cancel_btn];
    }
    chain(f);

    [f->root setDocumentView:f->page];
    [parent addSubview:f->root];
    layout(f);
    [f->window addObserver:f->ear forKeyPath:@"firstResponder" options:0 context:NULL];

    /* Somebody has to see the form to answer it. */
    if ([NSApp isHidden])
        [NSApp unhide:nil];
    if ([f->window isMiniaturized])
        [f->window deminiaturize:nil];
    else if (![f->window isVisible])
        [f->window makeKeyAndOrderFront:nil];
    return 0;
}

static void guest_resize(void *ctx, int32_t w, int32_t h)
{
    dlg_form *f = ctx;
    /* The page of a tab does not size what is in it. */
    [f->root setFrame:NSMakeRect(0, 0, w, h)];
    layout(f);
}

static void guest_focus(void *ctx, int32_t how)
{
    dlg_form *f = ctx;
    int       i;
    (void)how;
    /* Back from another tab, the user goes on where they were. */
    if (f->last && [f->window makeFirstResponder:f->last])
        return;
    /* Not every control takes the keyboard: that is a setting of the user. */
    for (i = 0; i < f->nfields; i++)
        if ([f->fields[i].ctl canBecomeKeyView] && [f->window makeFirstResponder:f->fields[i].ctl])
            return;
    [f->window makeFirstResponder:f->page];
}

static int32_t guest_key(void *ctx, uint32_t key, uint32_t mods)
{
    dlg_form *f = ctx;
    NSView   *h = with_keyboard(f);
    id        r = [f->window firstResponder];
    int       i;

    /* A letter that is being composed has the first say on every key. */
    if ([r isKindOfClass:[NSTextView class]] && [(NSTextView *)r hasMarkedText])
        return 0;
    if (key == QUEVU_KEY_TAB && !(mods & ~QUEVU_MOD_SHIFT)) {
        /* A memo would take it as one more letter. */
        if (![h isKindOfClass:[NSTextView class]])
            return 0;
        if (mods)
            [f->window selectKeyViewPrecedingView:h];
        else
            [f->window selectKeyViewFollowingView:h];
        return 1;
    }
    if (mods || (key != QUEVU_KEY_ENTER && key != QUEVU_KEY_ESCAPE))
        return 0;
    for (i = 0; key == QUEVU_KEY_ENTER && h && i < f->nfields; i++) {
        /* In a memo Enter starts a line. */
        if (f->fields[i].kind == DLG_MEMO && h == f->fields[i].ctl)
            return 0;
        if (h == f->fields[i].browse) {
            emit(f, DLG_BROWSE + (uint32_t)i);
            return 1;
        }
    }
    /* Enter on a button is that button; anywhere else it is OK. Escape is
     * Cancel, and with no Cancel, the one button there is. */
    emit(f, f->cancel_btn && (key == QUEVU_KEY_ESCAPE || h == f->cancel_btn) ? DLG_CANCEL : DLG_OK);
    return 1;
}

static void guest_destroy(void *ctx)
{
    dlg_form *f = ctx;
    int       i;

    [f->window removeObserver:f->ear forKeyPath:@"firstResponder"];
    if (with_keyboard(f))
        [f->window makeFirstResponder:nil];
    [f->root removeFromSuperview];
    for (i = 0; i < f->nfields; i++) {
        field *d = &f->fields[i];
        [d->title release];
        if (d->box != d->ctl)
            [d->box release];
        [d->ctl release];
        [d->browse setTarget:nil];
        [d->browse release];
    }
    [f->ok_btn setTarget:nil];
    [f->cancel_btn setTarget:nil];
    [f->ok_btn release];
    [f->cancel_btn release];
    [f->message release];
    [f->page release];
    [f->root release];
    [f->ear release];
}

void *dlg_form_guest(dlg_form *f)
{
    f->guest.size = sizeof f->guest;
    f->guest.ctx = f;
    f->guest.create = guest_create;
    f->guest.resize = guest_resize;
    f->guest.focus = guest_focus;
    f->guest.key = guest_key;
    f->guest.destroy = guest_destroy;
    return &f->guest;
}

/* ---- what the program asks of a form that is open ---- */

static void say(dlg_form *f, const char *text)
{
    [f->message setStringValue:dlg_str(text)];
    [f->message setHidden:text[0] == 0];
    layout(f);
}

static void call_browse(void *ctx, void *window)
{
    dlg_browse *b = ctx;
    dlg_form   *f = b->form;
    field      *d = &f->fields[b->field];
    char       *start = value_of(d), *title = dlg_copy(d->label), *path, *at;

    (void)window;
    for (at = title; *at; at++)
        if (*at == '\n')
            *at = ' ';
    path = dlg_run_picker(d->kind, 0, title, f->all_files, d->options, d->noptions, start);
    if (path) {
        [(NSTextField *)d->ctl setStringValue:dlg_str(path)];
        free(path);
        say(f, "");
        [f->window makeFirstResponder:d->ctl];
    }
    free(title);
    free(start);
    f->busy = 0;
}

void *dlg_browse_fn(void)
{
    return (void *)call_browse;
}

static void call_complain(void *ctx, void *window)
{
    dlg_complain *c = ctx;
    (void)window;
    say(c->form, c->text);
    [c->form->window makeFirstResponder:c->form->fields[c->field].ctl];
    c->form->busy = 0;
}

void *dlg_complain_fn(void)
{
    return (void *)call_complain;
}
