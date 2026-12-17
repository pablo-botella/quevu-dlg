//go:build cgo && !android && !quevu_nogui

/* See gtktest.go. */
#include <gtk/gtk.h>
#include <stdlib.h>
#include <string.h>

#include "gtktest.h"

static GMutex lock;
static GCond  cond;

/* Everything on the screen, looked through in no order. */
static void walk(GtkWidget *w, GPtrArray *out)
{
    if (!gtk_widget_get_mapped(w))
        return;
    if (GTK_IS_ENTRY(w) || GTK_IS_TEXT_VIEW(w) || GTK_IS_COMBO_BOX(w) || GTK_IS_BUTTON(w)) {
        g_ptr_array_add(out, w);
        return;
    }
    if (GTK_IS_CONTAINER(w)) {
        GList *all = gtk_container_get_children(GTK_CONTAINER(w)), *at;
        for (at = all; at; at = at->next)
            walk(at->data, out);
        g_list_free(all);
    }
}

static GtkWidget *named(GtkWidget *w, const char *name)
{
    GtkWidget *found = NULL;
    if (strcmp(gtk_widget_get_name(w), name) == 0 && gtk_widget_get_mapped(w))
        return w;
    if (GTK_IS_CONTAINER(w)) {
        GList *all = gtk_container_get_children(GTK_CONTAINER(w)), *at;
        for (at = all; at && !found; at = at->next)
            found = named(at->data, name);
        g_list_free(all);
    }
    return found;
}

static GtkWidget *toplevel(int picker, const char *title)
{
    GList     *all = gtk_window_list_toplevels(), *at;
    GtkWidget *found = NULL;
    for (at = all; at; at = at->next) {
        const char *t = gtk_window_get_title(at->data);
        if (!gtk_widget_get_visible(at->data) || !t || (GTK_IS_FILE_CHOOSER_DIALOG(at->data) != 0) != picker)
            continue;
        if (!title || strcmp(t, title) == 0)
            found = at->data;
    }
    g_list_free(all);
    return found;
}

/* Where a widget is, from the corner of another. */
static GtkAllocation place(GtkWidget *w, GtkWidget *in)
{
    GtkAllocation a;
    gtk_widget_get_allocation(w, &a);
    gtk_widget_translate_coordinates(w, in, 0, 0, &a.x, &a.y);
    return a;
}

static gint by_place(gconstpointer a, gconstpointer b, gpointer in)
{
    GtkAllocation p = place(*(GtkWidget **)a, in), q = place(*(GtkWidget **)b, in);
    return abs(p.y - q.y) > 12 ? p.y - q.y : p.x - q.x;
}

static char *copy(const char *s)
{
    return strdup(s ? s : "");
}

static char *text_of(GtkWidget *w)
{
    if (GTK_IS_ENTRY(w))
        return copy(gtk_entry_get_text(GTK_ENTRY(w)));
    if (GTK_IS_TEXT_VIEW(w)) {
        GtkTextIter from, to;
        gtk_text_buffer_get_bounds(gtk_text_view_get_buffer(GTK_TEXT_VIEW(w)), &from, &to);
        return gtk_text_iter_get_text(&from, &to);
    }
    if (GTK_IS_COMBO_BOX_TEXT(w))
        return gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(w));
    if (GTK_IS_TOGGLE_BUTTON(w))
        return copy(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) ? "true" : "false");
    return copy(gtk_button_get_label(GTK_BUTTON(w)));
}

static void set_text(GtkWidget *w, const char *s)
{
    if (GTK_IS_ENTRY(w))
        gtk_entry_set_text(GTK_ENTRY(w), s);
    else if (GTK_IS_TEXT_VIEW(w))
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(w)), s, -1);
    else if (GTK_IS_COMBO_BOX(w)) {
        GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(w));
        GtkTreeIter   at;
        gboolean      more = gtk_tree_model_get_iter_first(m, &at);
        for (; more; more = gtk_tree_model_iter_next(m, &at)) {
            char *t;
            gtk_tree_model_get(m, &at, 0, &t, -1);
            if (strcmp(t, s) == 0)
                gtk_combo_box_set_active_iter(GTK_COMBO_BOX(w), &at);
            g_free(t);
        }
    }
}

/* A key goes the way of the ones of the keyboard. */
static void press(GtkWidget *window, guint key)
{
    GdkEvent     *ev = gdk_event_new(GDK_KEY_PRESS);
    GdkKeymapKey *keys = NULL;
    int           n = 0;

    ev->key.window = g_object_ref(gtk_widget_get_window(window));
    ev->key.send_event = TRUE;
    ev->key.time = GDK_CURRENT_TIME;
    ev->key.keyval = key;
    if (gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(gdk_display_get_default()), key, &keys, &n) && n)
        ev->key.hardware_keycode = (guint16)keys[0].keycode;
    g_free(keys);
    gdk_event_set_device(ev, gdk_seat_get_keyboard(gdk_display_get_default_seat(gdk_display_get_default())));
    gtk_main_do_event(ev);
    ev->type = GDK_KEY_RELEASE;
    gtk_main_do_event(ev);
    gdk_event_free(ev);
}

static void wheel(GtkWidget *w, int down)
{
    GdkEvent *ev = gdk_event_new(GDK_SCROLL);
    w = gtk_widget_get_ancestor(w, GTK_TYPE_SCROLLED_WINDOW);
    ev->scroll.window = g_object_ref(gtk_widget_get_window(w));
    ev->scroll.send_event = TRUE;
    ev->scroll.time = GDK_CURRENT_TIME;
    ev->scroll.direction = down ? GDK_SCROLL_DOWN : GDK_SCROLL_UP;
    gdk_event_set_device(ev, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
    gtk_widget_event(w, ev);
    gdk_event_free(ev);
}

static gboolean run(gpointer data)
{
    gt_job        *j = data;
    GtkWidget     *window = toplevel(0, NULL), *picker = toplevel(1, NULL), *form, *w = NULL, *h;
    GPtrArray     *all = g_ptr_array_new();
    GtkAllocation  a = {0};
    int            i;

    form = window ? named(window, "quevu-dlg") : NULL;
    if (form) {
        walk(form, all);
        g_ptr_array_sort_with_data(all, by_place, form);
    }
    i = j->op == GT_WHEEL && j->i < 0 ? -j->i - 1 : j->i;
    if (i >= 0 && i < (int)all->len) {
        w = all->pdata[i];
        a = place(w, form);
    }
    switch (j->op) {
    case GT_CONTROLS:
        j->n = (int)all->len;
        break;
    case GT_FOCUSED:
        j->n = -1;
        h = window ? gtk_window_get_focus(GTK_WINDOW(window)) : NULL;
        for (i = 0; h && i < (int)all->len; i++)
            if (h == all->pdata[i] || gtk_widget_is_ancestor(h, all->pdata[i]))
                j->n = i;
        break;
    case GT_TEXT:
        j->out = w ? text_of(w) : NULL;
        break;
    case GT_SET_TEXT:
        if (w)
            set_text(w, j->text);
        break;
    case GT_CLICK:
        if (w)
            gtk_button_clicked(GTK_BUTTON(w));
        break;
    case GT_KEY:
        if (window)
            press(window, (guint)j->i);
        break;
    case GT_MESSAGE:
        h = form ? named(form, "quevu-dlg-message") : NULL;
        j->out = copy(h ? gtk_label_get_text(GTK_LABEL(h)) : "");
        break;
    case GT_WIDTH:
        j->n = a.width;
        break;
    case GT_HEIGHT:
        j->n = a.height;
        break;
    case GT_IN_SIGHT:
        j->n = w && a.y >= 0 && a.y + a.height <= gtk_widget_get_allocated_height(form);
        break;
    case GT_WHEEL:
        if (w)
            wheel(w, j->i >= 0);
        break;
    case GT_SCROLLED:
        j->n = form ? (int)gtk_adjustment_get_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(form))) : 0;
        break;
    case GT_RESIZE:
        gtk_window_resize(GTK_WINDOW(window), j->i >> 16, j->i & 0xffff);
        break;
    case GT_MINIMIZE:
        gtk_window_iconify(GTK_WINDOW(window));
        break;
    case GT_MINIMIZED:
        j->n = window && gdk_window_get_state(gtk_widget_get_window(window)) & GDK_WINDOW_STATE_ICONIFIED ? 1 : 0;
        break;
    case GT_PICKER:
        j->n = toplevel(1, j->text) != NULL;
        break;
    case GT_PICK:
        if (picker && strchr(j->text, '/'))
            gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(picker), j->text);
        else if (picker)
            gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(picker), j->text);
        break;
    case GT_PICKER_FILE:
        j->out = picker ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(picker)) : NULL;
        break;
    case GT_ACCEPT:
    case GT_CANCEL:
        if (picker)
            gtk_button_clicked(GTK_BUTTON(gtk_dialog_get_widget_for_response(
                GTK_DIALOG(picker), j->op == GT_ACCEPT ? GTK_RESPONSE_ACCEPT : GTK_RESPONSE_CANCEL)));
        break;
    }
    g_ptr_array_free(all, TRUE);

    g_mutex_lock(&lock);
    j->done = 1;
    g_cond_broadcast(&cond);
    g_mutex_unlock(&lock);
    return FALSE;
}

void gt_run(gt_job *job)
{
    g_idle_add(run, job);
    g_mutex_lock(&lock);
    while (!job->done)
        g_cond_wait(&cond, &lock);
    g_mutex_unlock(&lock);
}
