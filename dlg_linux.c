//go:build cgo && !android && !quevu_nogui

/*
 * dlg for Linux: the form, with GTK 3. See dlg.h.
 *
 * GTK does the fonts, the scale and the walk with Tab, and shares out the
 * place. A form is a grid inside a scrolled window: labels in the first
 * column, what is filled in, in the second.
 */
#include <stdlib.h>
#include <string.h>

#include "dlg_gtk_linux.h"
#include "quevu_guest.h"

/* In the units of the toolkit, the same as in other systems. */
enum { PAD = 16, GAP = 8, LABEL_MAX = 260, FIELD_MAX = 480, FIELD_MIN = 160, NUMBER = 140 };

typedef struct field {
    int        kind;
    char      *label, *value;
    char     **options;
    int        noptions;
    int        wrap;  /* the label takes the lines it needs */
    int        lines; /* of a memo or a view, the fewest to show */
    GtkWidget *ctl, *browse;
} field;

struct dlg_form {
    quevu_guest guest;
    char       *ok, *cancel, *browse, *all_files; /* cancel is null with one button */
    field      *fields;
    int         nfields;

    /* The thread of the window. */
    GtkWidget *window, *root, *message, *ok_btn, *cancel_btn; /* no cancel_btn with one button */
    GtkWidget *last;    /* the widget that had the keyboard */
    gulong     watcher; /* what tells who has it */
    int        busy;    /* an event is being attended to */

    const quevu_site *site;
};

/* ---- the form, before the window ---- */

dlg_form *dlg_form_new(const char *ok, const char *cancel, const char *browse, const char *all_files)
{
    dlg_form *f = dlg_alloc(sizeof *f);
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
    switch (d->kind) {
    case DLG_NOTE:
    case DLG_VIEW:
        return dlg_copy("");
    case DLG_CHECK:
        return dlg_copy(G(gtk_toggle_button_get_active)((GtkToggleButton *)d->ctl) ? "true" : "false");
    case DLG_LIST: {
        int at = G(gtk_combo_box_get_active)((GtkComboBox *)d->ctl);
        return dlg_copy(at >= 0 && at < d->noptions ? d->options[at] : "");
    }
    case DLG_MEMO: {
        GtkTextBuffer *b = G(gtk_text_view_get_buffer)((GtkTextView *)d->ctl);
        GtkTextIter    from, to;
        char          *text, *out;
        G(gtk_text_buffer_get_bounds)(b, &from, &to);
        text = G(gtk_text_buffer_get_text)(b, &from, &to, FALSE);
        out = dlg_copy(text);
        G(g_free)(text);
        return out;
    }
    default:
        return dlg_copy(G(gtk_entry_get_text)((GtkEntry *)d->ctl));
    }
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

static void on_ok(GtkWidget *b, gpointer data)
{
    (void)b;
    emit(data, DLG_OK);
}

static void on_cancel(GtkWidget *b, gpointer data)
{
    (void)b;
    emit(data, DLG_CANCEL);
}

static void on_browse(GtkWidget *b, gpointer data)
{
    dlg_form *f = data;
    int       i;
    for (i = 0; i < f->nfields; i++)
        if (f->fields[i].browse == b)
            emit(f, DLG_BROWSE + (uint32_t)i);
}

/* The form remembers where the keyboard was, for when its tab is back. */
static void on_window_focus(GtkWindow *window, GtkWidget *w, gpointer data)
{
    dlg_form *f = data;
    (void)window;
    if (w && G(gtk_widget_is_ancestor)(w, f->root))
        f->last = w;
}

/*
 * The wheel over a memo moves its text, and with no more text that way,
 * the form.
 */
static gboolean on_memo_wheel(GtkWidget *scroll, GdkEvent *ev, gpointer data)
{
    dlg_form      *f = data;
    GtkAdjustment *a = G(gtk_scrolled_window_get_vadjustment)((GtkScrolledWindow *)scroll);
    double         at = G(gtk_adjustment_get_value)(a), dx = 0, dy = 0;
    int            stuck;

    if (ev->scroll.direction == GDK_SCROLL_UP)
        dy = -1;
    else if (ev->scroll.direction == GDK_SCROLL_DOWN)
        dy = 1;
    else if (ev->scroll.direction != GDK_SCROLL_SMOOTH || !G(gdk_event_get_scroll_deltas)(ev, &dx, &dy))
        return FALSE;
    if (dy < 0)
        stuck = at <= G(gtk_adjustment_get_lower)(a);
    else if (dy > 0)
        stuck = at >= G(gtk_adjustment_get_upper)(a) - G(gtk_adjustment_get_page_size)(a);
    else
        return FALSE;
    if (stuck)
        G(gtk_widget_event)(f->root, ev);
    return stuck;
}

/* ---- the widgets ---- */

/* How wide and high a text is in the font of a widget. */
static void measure(GtkWidget *w, const char *text, int *width, int *height)
{
    PangoLayout *l = G(gtk_widget_create_pango_layout)(w, text);
    G(pango_layout_get_pixel_size)(l, width, height);
    G(g_object_unref)(l);
}

/* The toolkit wants the widths of texts in characters. */
static int chars(GtkWidget *w, int width)
{
    int ten, h;
    measure(w, "0123456789", &ten, &h);
    return ten > 0 ? width * 10 / ten : width / 8;
}

/*
 * Keeps a label to a width, in the lines it needs or in one, cut short.
 * One that fits is left alone, and the rest can still be narrower.
 */
static void fit(GtkWidget *label, int width, int wrap)
{
    GtkLabel *l = (GtkLabel *)label;
    int       w, h;

    measure(label, G(gtk_label_get_text)(l), &w, &h);
    if (w <= width)
        return;
    if (wrap) {
        G(gtk_label_set_line_wrap)(l, TRUE);
        G(gtk_label_set_line_wrap_mode)(l, PANGO_WRAP_WORD_CHAR);
    } else {
        G(gtk_label_set_ellipsize)(l, PANGO_ELLIPSIZE_END);
    }
    G(gtk_label_set_max_width_chars)(l, chars(label, width));
}

static GtkWidget *new_label(const char *text, int wrap)
{
    GtkWidget *l = G(gtk_label_new)(text);
    G(gtk_label_set_xalign)((GtkLabel *)l, 0);
    G(gtk_widget_set_halign)(l, GTK_ALIGN_START);
    G(gtk_widget_set_valign)(l, GTK_ALIGN_START);
    if (!wrap)
        G(gtk_label_set_single_line_mode)((GtkLabel *)l, TRUE);
    return l;
}

/* A text across the form, in the lines it needs. */
static GtkWidget *new_note(const char *text)
{
    GtkWidget *l = new_label(text, 1);
    G(gtk_label_set_line_wrap)((GtkLabel *)l, TRUE);
    G(gtk_label_set_line_wrap_mode)((GtkLabel *)l, PANGO_WRAP_WORD_CHAR);
    G(gtk_label_set_max_width_chars)((GtkLabel *)l, chars(l, LABEL_MAX + FIELD_MAX));
    return l;
}

static GtkWidget *new_memo(dlg_form *f, field *d)
{
    GtkWidget     *scroll = G(gtk_scrolled_window_new)(NULL, NULL);
    GtkWidget     *view = G(gtk_text_view_new)();
    GtkTextView   *t = (GtkTextView *)view;
    GtkTextBuffer *b = G(gtk_text_view_get_buffer)(t);
    GtkTextIter    start;
    int            w, h;

    G(gtk_text_view_set_wrap_mode)(t, GTK_WRAP_WORD_CHAR);
    G(gtk_text_view_set_accepts_tab)(t, FALSE);
    G(gtk_text_view_set_editable)(t, d->kind == DLG_MEMO);
    G(gtk_text_view_set_left_margin)(t, 6);
    G(gtk_text_view_set_right_margin)(t, 6);
    G(gtk_text_view_set_top_margin)(t, 4);
    G(gtk_text_view_set_bottom_margin)(t, 4);
    G(gtk_text_buffer_set_text)(b, d->value, -1);
    G(gtk_text_buffer_get_start_iter)(b, &start);
    G(gtk_text_buffer_place_cursor)(b, &start);

    measure(view, "X", &w, &h);
    G(gtk_scrolled_window_set_policy)((GtkScrolledWindow *)scroll, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    G(gtk_scrolled_window_set_shadow_type)((GtkScrolledWindow *)scroll, GTK_SHADOW_IN);
    G(gtk_widget_set_size_request)(scroll, FIELD_MIN, h * d->lines + 10);
    G(gtk_widget_set_hexpand)(scroll, TRUE);
    G(gtk_widget_set_vexpand)(scroll, TRUE);
    G(gtk_container_add)((GtkContainer *)scroll, view);
    SIGNAL(scroll, "scroll-event", on_memo_wheel, f);
    d->ctl = view;
    return scroll;
}

/* The widget of a field in the second column. */
static GtkWidget *new_field(dlg_form *f, field *d, GtkSizeGroup *wide)
{
    GtkWidget *w, *box;
    int        k;

    if (d->kind == DLG_MEMO || d->kind == DLG_VIEW)
        return new_memo(f, d);
    if (d->kind == DLG_CHECK) {
        GtkWidget *label;
        d->ctl = w = G(gtk_check_button_new_with_label)(d->label);
        G(gtk_toggle_button_set_active)((GtkToggleButton *)w, strcmp(d->value, "true") == 0);
        label = G(gtk_bin_get_child)((GtkBin *)w);
        G(gtk_label_set_xalign)((GtkLabel *)label, 0);
        fit(label, FIELD_MAX - 24, d->wrap);
        G(gtk_widget_set_halign)(w, GTK_ALIGN_START);
        return w;
    }
    if (d->kind == DLG_LIST) {
        d->ctl = w = G(gtk_combo_box_text_new)();
        for (k = 0; k < d->noptions; k++) {
            G(gtk_combo_box_text_append_text)((GtkComboBoxText *)w, d->options[k]);
            if (strcmp(d->options[k], d->value) == 0)
                G(gtk_combo_box_set_active)((GtkComboBox *)w, k);
        }
        G(gtk_widget_set_halign)(w, GTK_ALIGN_START);
        G(gtk_widget_set_size_request)(w, FIELD_MIN, -1);
        G(gtk_size_group_add_widget)(wide, w);
        return w;
    }
    d->ctl = w = G(gtk_entry_new)();
    G(gtk_entry_set_text)((GtkEntry *)w, d->value);
    if (d->kind == DLG_PASSWORD) {
        G(gtk_entry_set_visibility)((GtkEntry *)w, FALSE);
        G(gtk_entry_set_input_purpose)((GtkEntry *)w, GTK_INPUT_PURPOSE_PASSWORD);
    }
    G(gtk_widget_set_halign)(w, GTK_ALIGN_START);
    if (d->kind == DLG_NUMBER) {
        G(gtk_entry_set_width_chars)((GtkEntry *)w, 4);
        G(gtk_entry_set_max_width_chars)((GtkEntry *)w, chars(w, NUMBER - 18));
        return w;
    }
    G(gtk_entry_set_width_chars)((GtkEntry *)w, 8);
    if (d->kind < DLG_FILE) {
        G(gtk_entry_set_max_width_chars)((GtkEntry *)w, chars(w, FIELD_MAX - 18));
        G(gtk_widget_set_size_request)(w, FIELD_MIN, -1);
        G(gtk_size_group_add_widget)(wide, w);
        return w;
    }
    G(gtk_entry_set_max_width_chars)((GtkEntry *)w, 8);
    G(gtk_widget_set_halign)(w, GTK_ALIGN_FILL);
    G(gtk_widget_set_hexpand)(w, TRUE);
    box = G(gtk_box_new)(GTK_ORIENTATION_HORIZONTAL, 6);
    d->browse = G(gtk_button_new_with_label)(f->browse);
    SIGNAL(d->browse, "clicked", on_browse, f);
    G(gtk_box_pack_start)((GtkBox *)box, w, TRUE, TRUE, 0);
    G(gtk_box_pack_start)((GtkBox *)box, d->browse, FALSE, FALSE, 0);
    G(gtk_widget_set_hexpand)(box, FALSE);
    G(gtk_widget_set_halign)(box, GTK_ALIGN_START);
    G(gtk_size_group_add_widget)(wide, box);
    return box;
}

static void fill(dlg_form *f, GtkGrid *grid)
{
    /* All the fields of a form are as wide, but for numbers and memos. */
    GtkSizeGroup *wide = G(gtk_size_group_new)(GTK_SIZE_GROUP_HORIZONTAL);
    GtkWidget    *model = G(gtk_entry_new)(), *buttons;
    PangoAttrList *red;
    int           i, row_h, w, h;

    G(g_object_ref_sink)(model);
    G(gtk_widget_show)(model); /* one that is not shown measures nothing */
    G(gtk_widget_get_preferred_height)(model, &row_h, NULL);
    for (i = 0; i < f->nfields; i++) {
        field     *d = &f->fields[i];
        GtkWidget *at;
        if (d->kind == DLG_NOTE) {
            G(gtk_grid_attach)(grid, new_note(d->label), 0, i, 2, 1);
            continue;
        }
        at = new_field(f, d, wide);
        if (d->kind != DLG_MEMO && d->kind != DLG_VIEW)
            G(gtk_widget_set_valign)(at, GTK_ALIGN_START);
        G(gtk_widget_set_hexpand)(at, d->kind == DLG_MEMO || d->kind == DLG_VIEW);
        G(gtk_grid_attach)(grid, at, 1, i, 1, 1);
        if (d->kind == DLG_CHECK) {
            G(gtk_widget_show_all)(at);
            G(gtk_widget_get_preferred_height)(at, &h, NULL);
            if (h < row_h)
                G(gtk_widget_set_size_request)(at, -1, row_h);
        } else if (d->label[0]) {
            GtkWidget *l = new_label(d->label, d->wrap);
            fit(l, LABEL_MAX, d->wrap);
            /* It does not give its place away to the field. */
            measure(l, d->label, &w, &h);
            G(gtk_widget_set_size_request)(l, w < LABEL_MAX ? w : LABEL_MAX, -1);
            /* Its first line is level with the field. */
            measure(l, "X", &w, &h);
            if (h < row_h)
                G(gtk_widget_set_margin_top)(l, (row_h - h) / 2);
            G(gtk_grid_attach)(grid, l, 0, i, 1, 1);
            /* What is read aloud for the field is its label. */
            G(gtk_label_set_mnemonic_widget)((GtkLabel *)l, d->ctl);
        }
    }
    G(g_object_unref)(model);
    G(g_object_unref)(wide); /* its widgets keep it */

    f->message = new_note("");
    G(gtk_widget_set_name)(f->message, "quevu-dlg-message");
    red = G(pango_attr_list_new)();
    G(pango_attr_list_insert)(red, G(pango_attr_foreground_new)(0xc000, 0x1c00, 0x2800));
    G(gtk_label_set_attributes)((GtkLabel *)f->message, red);
    G(pango_attr_list_unref)(red);
    G(gtk_grid_attach)(grid, f->message, 0, f->nfields, 2, 1);

    buttons = G(gtk_box_new)(GTK_ORIENTATION_HORIZONTAL, GAP);
    G(gtk_box_set_homogeneous)((GtkBox *)buttons, TRUE);
    G(gtk_widget_set_halign)(buttons, GTK_ALIGN_START);
    G(gtk_widget_set_margin_top)(buttons, GAP);
    f->ok_btn = G(gtk_button_new_with_label)(f->ok);
    SIGNAL(f->ok_btn, "clicked", on_ok, f);
    G(gtk_widget_set_size_request)(f->ok_btn, 88, -1);
    G(gtk_box_pack_start)((GtkBox *)buttons, f->ok_btn, TRUE, TRUE, 0);
    if (f->cancel) {
        f->cancel_btn = G(gtk_button_new_with_label)(f->cancel);
        SIGNAL(f->cancel_btn, "clicked", on_cancel, f);
        G(gtk_box_pack_start)((GtkBox *)buttons, f->cancel_btn, TRUE, TRUE, 0);
    }
    G(gtk_grid_attach)(grid, buttons, 1, f->nfields + 1, 1, 1);
}

/* ---- the guest ---- */

static int32_t guest_create(void *ctx, const quevu_site *site)
{
    dlg_form          *f = ctx;
    GtkWidget         *view, *grid;
    GtkScrolledWindow *scroll;
    GdkWindow         *gdk;

    /* A window too old to hear what the user does. */
    if (site->size < offsetof(quevu_site, emit) + sizeof site->emit)
        return -1;
    if (!dlg_gtk_load())
        return -1;
    f->site = site;
    f->window = site->window;

    f->root = G(gtk_scrolled_window_new)(NULL, NULL);
    G(gtk_widget_set_name)(f->root, "quevu-dlg");
    scroll = (GtkScrolledWindow *)f->root;
    /* Too narrow, it is cut on the right: the window can be as small as
     * the user likes. */
    G(gtk_scrolled_window_set_policy)(scroll, GTK_POLICY_EXTERNAL, GTK_POLICY_AUTOMATIC);
    /* The bar has a place of its own, and not over the fields. */
    G(gtk_scrolled_window_set_overlay_scrolling)(scroll, FALSE);
    view = G(gtk_viewport_new)(NULL, NULL);
    G(gtk_viewport_set_shadow_type)((GtkViewport *)view, GTK_SHADOW_NONE);
    grid = G(gtk_grid_new)();
    G(gtk_container_set_border_width)((GtkContainer *)grid, PAD);
    G(gtk_grid_set_row_spacing)((GtkGrid *)grid, GAP);
    G(gtk_grid_set_column_spacing)((GtkGrid *)grid, 12);
    G(gtk_container_add)((GtkContainer *)view, grid);
    G(gtk_container_add)((GtkContainer *)scroll, view);
    /* In its place before it is filled: the font is the one of the window. */
    G(gtk_container_add)((GtkContainer *)site->parent, f->root);
    fill(f, (GtkGrid *)grid);
    /* The form follows the keyboard. */
    G(gtk_container_set_focus_vadjustment)((GtkContainer *)grid, G(gtk_scrolled_window_get_vadjustment)(scroll));
    G(gtk_widget_show_all)(f->root);
    G(gtk_widget_hide)(f->message);
    f->watcher = SIGNAL(f->window, "set-focus", on_window_focus, f);

    /* Somebody has to see the form to answer it. */
    gdk = G(gtk_widget_get_window)(f->window);
    if (!G(gtk_widget_get_visible)(f->window) || (gdk && G(gdk_window_get_state)(gdk) & GDK_WINDOW_STATE_ICONIFIED))
        G(gtk_window_present)((GtkWindow *)f->window);
    return 0;
}

static void guest_focus(void *ctx, int32_t how)
{
    dlg_form *f = ctx;
    int       i;
    (void)how;
    /* Back from another tab, the user goes on where they were. */
    if (f->last) {
        G(gtk_widget_grab_focus)(f->last);
        return;
    }
    for (i = 0; i < f->nfields; i++)
        if (f->fields[i].ctl) {
            G(gtk_widget_grab_focus)(f->fields[i].ctl);
            return;
        }
    G(gtk_widget_grab_focus)(f->ok_btn);
}

static int32_t guest_key(void *ctx, uint32_t key, uint32_t mods)
{
    dlg_form  *f = ctx;
    GtkWidget *h = G(gtk_window_get_focus)((GtkWindow *)f->window);
    int        i;

    if (mods || (key != QUEVU_KEY_ENTER && key != QUEVU_KEY_ESCAPE))
        return 0;
    for (i = 0; i < f->nfields; i++) {
        field   *d = &f->fields[i];
        gboolean open = FALSE;
        /* While a list is open both keys are for the list. */
        if (d->kind == DLG_LIST) {
            G(g_object_get)(d->ctl, "popup-shown", &open, NULL);
            if (open)
                return 0;
        }
        /* In a memo Enter starts a line. */
        if (d->kind == DLG_MEMO && key == QUEVU_KEY_ENTER && h == d->ctl)
            return 0;
        if (key == QUEVU_KEY_ENTER && h && h == d->browse) {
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
    G(g_signal_handler_disconnect)(f->window, f->watcher);
    G(gtk_widget_destroy)(f->root);
}

void *dlg_form_guest(dlg_form *f)
{
    f->guest.size = sizeof f->guest;
    f->guest.ctx = f;
    f->guest.create = guest_create;
    f->guest.focus = guest_focus;
    f->guest.key = guest_key;
    f->guest.destroy = guest_destroy;
    return &f->guest;
}

/* ---- what the program asks of a form that is open ---- */

static void say(dlg_form *f, const char *text)
{
    G(gtk_label_set_text)((GtkLabel *)f->message, text);
    G(gtk_widget_set_visible)(f->message, text[0] != 0);
}

static void call_browse(void *ctx, void *window)
{
    dlg_browse *b = ctx;
    dlg_form   *f = b->form;
    field      *d = &f->fields[b->field];
    char       *start = dlg_copy(G(gtk_entry_get_text)((GtkEntry *)d->ctl)), *title = dlg_copy(d->label), *paths, *at;

    for (at = title; *at; at++)
        if (*at == '\n')
            *at = ' ';
    b->failed = !dlg_run_picker(window, d->kind, 0, title, f->all_files, d->options, d->noptions, start, &paths);
    if (paths) {
        G(gtk_entry_set_text)((GtkEntry *)d->ctl, paths);
        free(paths);
        say(f, "");
        G(gtk_widget_grab_focus)(d->ctl);
    }
    free(title);
    free(start);
    f->busy = 0;
}

static void call_complain(void *ctx, void *window)
{
    dlg_complain *c = ctx;
    (void)window;
    say(c->form, c->text);
    G(gtk_widget_grab_focus)(c->form->fields[c->field].ctl);
    c->form->busy = 0;
}

void *dlg_browse_fn(void)
{
    return (void *)call_browse;
}

void *dlg_complain_fn(void)
{
    return (void *)call_complain;
}
