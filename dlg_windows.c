//go:build cgo

/* dlg for Windows: the form. See dlg.h. */
#include <windows.h>
#include <stdlib.h>
#include <string.h>

#include "dlg_win.h"
#include "quevu_guest.h"

#define FORM_CLASS L"QuevuDlgForm"

enum { ID_OK = 1, ID_CANCEL = 2, ID_FIELD = 100 /* two for each: itself, its button */ };

typedef struct field {
    int     kind;
    WCHAR  *label, *value;
    WCHAR **options;
    int     noptions;
    int     wrap;  /* the label takes the lines it needs */
    int     lines; /* of a memo or a view, the fewest to show */
    HWND    title, ctl, browse;
    char   *result;
} field;

struct dlg_form {
    quevu_guest guest;
    WCHAR      *ok, *cancel, *browse, *all_files;
    field      *fields;
    int         nfields;

    /* The thread of the window. */
    HWND  box, message, ok_btn, cancel_btn;
    HWND  last; /* the control that had the keyboard */
    HFONT font;
    int   dpi, scroll;

    /* Between the two threads. */
    SRWLOCK            lock;
    CONDITION_VARIABLE cond;
    int                event, event_field, busy, over;
};

/* ---- the form, before the window ---- */

dlg_form *dlg_form_new(const char *ok, const char *cancel, const char *browse, const char *all_files)
{
    dlg_form *f = dlg_alloc(sizeof *f);
    f->ok = dlg_widen(ok);
    f->cancel = dlg_widen(cancel);
    f->browse = dlg_widen(browse);
    f->all_files = dlg_widen(all_files);
    InitializeSRWLock(&f->lock);
    InitializeConditionVariable(&f->cond);
    f->busy = 1;
    return f;
}

void dlg_form_add(dlg_form *f, int kind, const char *label, const char *value)
{
    field *d;
    f->fields = dlg_realloc(f->fields, (size_t)(f->nfields + 1) * sizeof *f->fields);
    d = &f->fields[f->nfields++];
    memset(d, 0, sizeof *d);
    d->kind = kind;
    d->label = dlg_widen(label);
    d->value = dlg_widen(value);
}

void dlg_form_option(dlg_form *f, const char *text)
{
    field *d = &f->fields[f->nfields - 1];
    d->options = dlg_realloc(d->options, (size_t)(d->noptions + 1) * sizeof *d->options);
    d->options[d->noptions++] = dlg_widen(text);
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
        free(d->result);
    }
    free(f->fields);
    free(f->ok);
    free(f->cancel);
    free(f->browse);
    free(f->all_files);
    free(f);
}

/* ---- events ---- */

int dlg_form_wait(dlg_form *f, int *field_out)
{
    int ev;
    AcquireSRWLockExclusive(&f->lock);
    f->busy = 0;
    while (!f->event && !f->over)
        SleepConditionVariableSRW(&f->cond, &f->lock, INFINITE, 0);
    ev = f->over ? DLG_END : f->event;
    *field_out = f->event_field;
    f->event = 0;
    f->busy = 1;
    ReleaseSRWLockExclusive(&f->lock);
    return ev;
}

void dlg_form_end(dlg_form *f)
{
    AcquireSRWLockExclusive(&f->lock);
    f->over = 1;
    WakeAllConditionVariable(&f->cond);
    ReleaseSRWLockExclusive(&f->lock);
}

const char *dlg_form_value(const dlg_form *f, int i)
{
    return f->fields[i].result;
}

static WCHAR *window_text(HWND h)
{
    int    n = GetWindowTextLengthW(h);
    WCHAR *w = dlg_alloc((size_t)(n + 1) * sizeof *w);
    GetWindowTextW(h, w, n + 1);
    return w;
}

/* Takes what every field holds. The lock is held. */
static void collect(dlg_form *f)
{
    int i;
    for (i = 0; i < f->nfields; i++) {
        field *d = &f->fields[i];
        free(d->result);
        d->result = NULL;
        if (d->kind == DLG_NOTE || d->kind == DLG_VIEW)
            continue;
        if (d->kind == DLG_CHECK) {
            d->result = dlg_narrow(SendMessageW(d->ctl, BM_GETCHECK, 0, 0) == BST_CHECKED ? L"true" : L"false");
        } else if (d->kind == DLG_LIST) {
            LRESULT sel = SendMessageW(d->ctl, CB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < d->noptions)
                d->result = dlg_narrow(d->options[sel]);
        } else {
            WCHAR *w = window_text(d->ctl);
            d->result = dlg_narrow(w);
            free(w);
        }
    }
}

/* An event while the last one is being attended to is dropped. */
static void emit(dlg_form *f, int ev, int i)
{
    AcquireSRWLockExclusive(&f->lock);
    if (!f->busy && !f->event && !f->over) {
        if (ev == DLG_OK)
            collect(f);
        f->event = ev;
        f->event_field = i;
        WakeAllConditionVariable(&f->cond);
    }
    ReleaseSRWLockExclusive(&f->lock);
}

/*
 * The program is done with the last event, or about to be: from here on it
 * reads nothing of the form, so the next one is welcome already. Without
 * this, what the user did before the program came back to dlg_form_wait
 * would be lost.
 */
static void attended(dlg_form *f)
{
    AcquireSRWLockExclusive(&f->lock);
    f->busy = 0;
    ReleaseSRWLockExclusive(&f->lock);
}

/* ---- layout ---- */

static int sc(const dlg_form *f, int v)
{
    return MulDiv(v, f->dpi, 96);
}

/* What a text measures: in one line, or folded to a width. */
static SIZE measure(HDC dc, const WCHAR *text, int width)
{
    RECT r = {0, 0, width, 0};
    SIZE s = {0, 0};
    UINT flags = DT_CALCRECT | DT_NOPREFIX | (width ? DT_WORDBREAK | DT_EDITCONTROL : DT_SINGLELINE);
    if (text[0]) {
        DrawTextW(dc, text, -1, &r, flags);
        s.cx = r.right, s.cy = r.bottom;
    }
    return s;
}

/* A view is a memo to read: both take their place in the same way. */
static int is_memo(const field *d)
{
    return d->kind == DLG_MEMO || d->kind == DLG_VIEW;
}

static int memo_count(const dlg_form *f)
{
    int i, n = 0;
    for (i = 0; i < f->nfields; i++)
        n += is_memo(&f->fields[i]);
    return n;
}

/*
 * Lays the form out in the width given, from the scroll position it is
 * at, and returns how high all of it is. Labels on the left, as wide as
 * the widest, up to a point; what is filled in, on the right. The memos share the spare
 * height. Without move it only measures.
 */
static int arrange(dlg_form *f, int width, int spare, int move)
{
    HDC         dc = GetDC(f->box);
    HGDIOBJ     old = SelectObject(dc, f->font);
    TEXTMETRICW tm;
    int         pad = sc(f, 16), gap = sc(f, 8), label_w = 0, x, w, y, h, row, i, browse_w, btn_w, cancel_w,
                wide, ctl_h, memos = memo_count(f);
    WCHAR      *msg = window_text(f->message);

    GetTextMetricsW(dc, &tm);
    row = tm.tmHeight + sc(f, 9);
    browse_w = measure(dc, f->browse, 0).cx + sc(f, 20);
    for (i = 0; i < f->nfields; i++)
        if (f->fields[i].title && f->fields[i].kind != DLG_NOTE) {
            /* Folded to a width it never gets to: the widest of its lines. */
            int lw = measure(dc, f->fields[i].label, f->fields[i].wrap ? 0x7fff : 0).cx;
            label_w = lw > label_w ? lw : label_w;
        }
    if (label_w > sc(f, 260))
        label_w = sc(f, 260);
    x = label_w ? pad + label_w + sc(f, 12) : pad;
    wide = width - x - pad;
    if (wide < sc(f, 160))
        wide = sc(f, 160);
    w = wide > sc(f, 480) ? sc(f, 480) : wide;

    y = pad - f->scroll;
    for (i = 0; i < f->nfields; i++) {
        field *d = &f->fields[i];
        int    cw = w, title_h = 0;
        if (d->kind == DLG_NOTE) {
            h = measure(dc, d->label, x + w - pad).cy;
            if (move)
                MoveWindow(d->title, pad, y, x + w - pad, h, TRUE);
            y += h + gap;
            continue;
        }
        h = row;
        if (is_memo(d)) {
            int share = spare / memos--;
            spare -= share;
            h += (d->lines - 1) * tm.tmHeight + share;
            cw = wide;
        }
        ctl_h = h;
        if (d->kind == DLG_CHECK && d->wrap) {
            /* Its label goes beside the box, and is folded there. */
            ctl_h = measure(dc, d->label, cw - sc(f, 24)).cy + row - tm.tmHeight;
            h = ctl_h = ctl_h > row ? ctl_h : row;
        }
        if (d->title) {
            title_h = d->wrap ? measure(dc, d->label, label_w).cy : tm.tmHeight;
            if (h < title_h + row - tm.tmHeight)
                h = title_h + row - tm.tmHeight;
        }
        if (!move) {
            y += h + gap;
            continue;
        }
        if (d->title)
            MoveWindow(d->title, pad, y + (row - tm.tmHeight) / 2, label_w, title_h, TRUE);
        if (d->kind == DLG_NUMBER)
            cw = sc(f, 140);
        if (d->browse) {
            cw -= browse_w + sc(f, 6);
            MoveWindow(d->browse, x + cw + sc(f, 6), y, browse_w, row, TRUE);
        }
        if (d->kind == DLG_LIST) {
            /* The height given is for the open list: closed, it decides. */
            RECT r;
            MoveWindow(d->ctl, x, y, cw, row + sc(f, 240), TRUE);
            GetWindowRect(d->ctl, &r);
            MoveWindow(d->ctl, x, y + (row - (int)(r.bottom - r.top)) / 2, cw, row + sc(f, 240), TRUE);
        } else {
            MoveWindow(d->ctl, x, y, cw, ctl_h, TRUE);
        }
        y += h + gap;
    }

    h = measure(dc, msg, x + w - pad).cy;
    if (move)
        MoveWindow(f->message, pad, y, x + w - pad, h, TRUE);
    if (h)
        y += h + gap;
    y += gap;
    btn_w = measure(dc, f->ok, 0).cx + sc(f, 24);
    cancel_w = measure(dc, f->cancel, 0).cx + sc(f, 24);
    if (btn_w < cancel_w)
        btn_w = cancel_w;
    if (btn_w < sc(f, 88))
        btn_w = sc(f, 88);
    h = row + sc(f, 2);
    if (move) {
        MoveWindow(f->ok_btn, x, y, btn_w, h, TRUE);
        MoveWindow(f->cancel_btn, x + btn_w + gap, y, btn_w, h, TRUE);
    }
    y += h + pad;

    free(msg);
    SelectObject(dc, old);
    ReleaseDC(f->box, dc);
    return y + f->scroll;
}

/* Lays the form out, with a scroll bar if it does not fit. */
static void layout(dlg_form *f)
{
    SCROLLINFO si = {0};
    RECT       r;
    int        again;

    si.cbSize = sizeof si;
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    GetClientRect(f->box, &r);
    if (r.right <= 0 || r.bottom <= 0)
        return;
    /* The bar takes some of the width, and that moves things again. */
    for (again = 0; again < 3; again++) {
        int width = r.right, total = arrange(f, width, 0, 0);
        int top = total > r.bottom ? total - (int)r.bottom : 0;
        int spare = total < r.bottom && memo_count(f) ? (int)r.bottom - total : 0;
        arrange(f, width, spare, 1);
        total += spare;
        si.nMax = total - 1;
        si.nPage = (UINT)r.bottom;
        si.nPos = f->scroll < top ? f->scroll : top;
        SetScrollInfo(f->box, SB_VERT, &si, TRUE);
        GetClientRect(f->box, &r);
        if (si.nPos == f->scroll && r.right == width)
            break;
        f->scroll = si.nPos;
    }
    InvalidateRect(f->box, NULL, TRUE);
}

static void scroll_to(dlg_form *f, int pos)
{
    SCROLLINFO si = {0};
    int        top;
    si.cbSize = sizeof si;
    si.fMask = SIF_RANGE | SIF_PAGE;
    if (!GetScrollInfo(f->box, SB_VERT, &si))
        return;
    top = si.nMax + 1 - (int)si.nPage;
    if (pos > top)
        pos = top;
    if (pos < 0)
        pos = 0;
    if (pos != f->scroll) {
        f->scroll = pos;
        layout(f);
    }
}

/* Brings a control into sight, or the top of it if it is too high. */
static void reveal(dlg_form *f, HWND h)
{
    RECT r, c;
    int  margin = sc(f, 16);
    GetWindowRect(h, &r);
    MapWindowPoints(NULL, f->box, (POINT *)&r, 2);
    GetClientRect(f->box, &c);
    if (r.top < 0)
        scroll_to(f, f->scroll + r.top - margin);
    else if (r.bottom > c.bottom)
        scroll_to(f, f->scroll + min(r.bottom - c.bottom + margin, r.top));
}

static void set_fonts(dlg_form *f)
{
    HWND h;
    for (h = GetWindow(f->box, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT))
        SendMessageW(h, WM_SETFONT, (WPARAM)f->font, TRUE);
}

static void take_site(dlg_form *f, const quevu_site *site)
{
    f->dpi = site->dpi ? (int)site->dpi : 96;
    f->font = site->font ? (HFONT)site->font : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
}

/* ---- the window of the form ---- */

/* Gives the keyboard to a control, with its text selected if it has one. */
static void enter(HWND h)
{
    SetFocus(h);
    if (SendMessageW(h, WM_GETDLGCODE, 0, 0) & DLGC_HASSETSEL)
        SendMessageW(h, EM_SETSEL, 0, -1);
}

static void command(dlg_form *f, int id, int code, HWND ctl)
{
    int i = (id - ID_FIELD) / 2, is_browse = (id - ID_FIELD) & 1, focused = BN_SETFOCUS;

    if (id >= ID_FIELD && !is_browse && f->fields[i].kind != DLG_CHECK)
        focused = f->fields[i].kind == DLG_LIST ? CBN_SETFOCUS : EN_SETFOCUS;
    if (code == focused) {
        f->last = ctl;
        reveal(f, ctl);
    } else if (code == BN_CLICKED && id == ID_OK) {
        emit(f, DLG_OK, 0);
    } else if (code == BN_CLICKED && id == ID_CANCEL) {
        emit(f, DLG_CANCEL, 0);
    } else if (code == BN_CLICKED && id >= ID_FIELD && is_browse) {
        emit(f, DLG_BROWSE, i);
    }
}

static void scroll_bar(dlg_form *f, int what)
{
    SCROLLINFO si = {0};
    int        line = sc(f, 32);
    si.cbSize = sizeof si;
    si.fMask = SIF_ALL;
    GetScrollInfo(f->box, SB_VERT, &si);
    switch (what) {
    case SB_LINEUP:
        scroll_to(f, f->scroll - line);
        break;
    case SB_LINEDOWN:
        scroll_to(f, f->scroll + line);
        break;
    case SB_PAGEUP:
        scroll_to(f, f->scroll - (int)si.nPage);
        break;
    case SB_PAGEDOWN:
        scroll_to(f, f->scroll + (int)si.nPage);
        break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION:
        scroll_to(f, si.nTrackPos);
        break;
    default:
        break;
    }
}

/* The procedure of every edit of the system, under the one of a memo. */
static WNDPROC edit_proc;

/* A memo is an edit that behaves as one more field of the form. */
static LRESULT CALLBACK memo_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (msg == WM_GETDLGCODE) {
        const MSG *m = (const MSG *)lparam;
        LRESULT    code = CallWindowProcW(edit_proc, hwnd, msg, wparam, lparam);
        /* Selected on the way in, the whole text would go with one key. */
        code &= ~DLGC_HASSETSEL;
        /* Tab goes to the next field. With Ctrl it is one more character. */
        if (m && m->message == WM_KEYDOWN && m->wParam == VK_TAB && GetKeyState(VK_CONTROL) >= 0)
            code &= ~(DLGC_WANTALLKEYS | DLGC_WANTTAB);
        return code;
    }
    if (msg == WM_CHAR && wparam == 1) {
        /* Ctrl+A: an edit to read does not do it by itself. */
        SendMessageW(hwnd, EM_SETSEL, 0, -1);
        return 0;
    }
    if (msg == WM_MOUSEWHEEL) {
        /* With no more text that way, the wheel is for the form. */
        SCROLLINFO si = {0};
        int        up = GET_WHEEL_DELTA_WPARAM(wparam) > 0;
        si.cbSize = sizeof si;
        si.fMask = SIF_ALL;
        if (!GetScrollInfo(hwnd, SB_VERT, &si) || (up ? si.nPos <= si.nMin : si.nPos + (int)si.nPage > si.nMax))
            return SendMessageW(GetParent(hwnd), msg, wparam, lparam);
    }
    return CallWindowProcW(edit_proc, hwnd, msg, wparam, lparam);
}

static LRESULT CALLBACK form_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    dlg_form *f = (dlg_form *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    if (!f)
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    switch (msg) {
    case WM_COMMAND:
        if (lparam)
            command(f, LOWORD(wparam), HIWORD(wparam), (HWND)lparam);
        return 0;
    case WM_CTLCOLORSTATIC:
        /* A view writes over its own text when it scrolls: not transparent. */
        SetBkColor((HDC)wparam, GetSysColor(COLOR_BTNFACE));
        SetTextColor((HDC)wparam, (HWND)lparam == f->message ? RGB(0xb0, 0x10, 0x10) : GetSysColor(COLOR_BTNTEXT));
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    case WM_CLOSE:
        /* A memo says this to its parent with some Escapes. The tab ends
         * in other ways. */
        return 0;
    case WM_VSCROLL:
        scroll_bar(f, LOWORD(wparam));
        return 0;
    case WM_MOUSEWHEEL:
        scroll_to(f, f->scroll - MulDiv(GET_WHEEL_DELTA_WPARAM(wparam), sc(f, 96), WHEEL_DELTA));
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

static HWND add(dlg_form *f, const WCHAR *cls, const WCHAR *text, DWORD style, DWORD ex, int id)
{
    return CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, f->box, (HMENU)(INT_PTR)id,
                           GetModuleHandleW(NULL), NULL);
}

/* A button takes & for the mark of a shortcut; here it is only a letter. */
static HWND add_button(dlg_form *f, const WCHAR *text, DWORD style, int id)
{
    WCHAR *t = dlg_alloc((size_t)(lstrlenW(text) * 2 + 1) * sizeof *t), *p = t;
    HWND   h;
    for (; *text; text++) {
        if (*text == L'&')
            *p++ = L'&';
        *p++ = *text;
    }
    h = add(f, L"BUTTON", t, style | WS_TABSTOP | BS_NOTIFY, 0, id);
    free(t);
    return h;
}

static void add_field(dlg_form *f, int i)
{
    field *d = &f->fields[i];
    int    id = ID_FIELD + i * 2, k;

    if (d->kind == DLG_NOTE) {
        d->title = add(f, L"STATIC", d->label, SS_NOPREFIX | SS_EDITCONTROL, 0, 0);
        return;
    }
    if (d->kind == DLG_CHECK) {
        d->ctl = add_button(f, d->label, BS_AUTOCHECKBOX | (d->wrap ? BS_MULTILINE : 0), id);
        SendMessageW(d->ctl, BM_SETCHECK, wcscmp(d->value, L"true") == 0 ? BST_CHECKED : BST_UNCHECKED, 0);
        return;
    }
    /* The label goes right before its control: screen readers rely on it. */
    d->title = add(f, L"STATIC", d->label, SS_NOPREFIX | (d->wrap ? SS_EDITCONTROL : SS_ENDELLIPSIS), 0, 0);
    if (d->kind == DLG_LIST) {
        d->ctl = add(f, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, id);
        for (k = 0; k < d->noptions; k++) {
            SendMessageW(d->ctl, CB_ADDSTRING, 0, (LPARAM)d->options[k]);
            if (wcscmp(d->options[k], d->value) == 0)
                SendMessageW(d->ctl, CB_SETCURSEL, (WPARAM)k, 0);
        }
        return;
    }
    if (is_memo(d)) {
        /* Without ES_AUTOHSCROLL it folds the lines that do not fit. */
        d->ctl = add(f, L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP |
                         (d->kind == DLG_VIEW ? ES_READONLY : 0),
                     WS_EX_CLIENTEDGE, id);
        edit_proc = (WNDPROC)SetWindowLongPtrW(d->ctl, GWLP_WNDPROC, (LONG_PTR)memo_proc);
    } else {
        d->ctl = add(f, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP | (d->kind == DLG_PASSWORD ? ES_PASSWORD : 0),
                     WS_EX_CLIENTEDGE, id);
    }
    SendMessageW(d->ctl, EM_SETLIMITTEXT, 0, 0);
    SetWindowTextW(d->ctl, d->value);
    if (d->kind >= DLG_FILE)
        d->browse = add_button(f, f->browse, BS_PUSHBUTTON, id + 1);
}

/* ---- the guest ---- */

static int32_t guest_create(void *ctx, const quevu_site *site)
{
    dlg_form   *f = ctx;
    HINSTANCE   inst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc = {0};
    HWND        top = site->window;
    int         i;

    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = form_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = FORM_CLASS;
    RegisterClassExW(&wc); /* from the second form on it is already there */

    take_site(f, site);
    f->box = CreateWindowExW(WS_EX_CONTROLPARENT, FORM_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_VSCROLL,
                             0, 0, 0, 0, site->parent, NULL, inst, NULL);
    if (!f->box)
        return -1;
    for (i = 0; i < f->nfields; i++)
        add_field(f, i);
    f->message = add(f, L"STATIC", L"", SS_NOPREFIX | SS_EDITCONTROL, 0, 0);
    f->ok_btn = add_button(f, f->ok, BS_DEFPUSHBUTTON, ID_OK);
    f->cancel_btn = add_button(f, f->cancel, BS_PUSHBUTTON, ID_CANCEL);
    set_fonts(f);
    SetWindowLongPtrW(f->box, GWLP_USERDATA, (LONG_PTR)f);

    /* Somebody has to see the form to answer it. */
    if (IsIconic(top) || !IsWindowVisible(top)) {
        ShowWindow(top, IsIconic(top) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(top);
    }
    return 0;
}

static void guest_resize(void *ctx, int32_t w, int32_t h)
{
    dlg_form *f = ctx;
    MoveWindow(f->box, 0, 0, w, h, TRUE);
    layout(f);
}

static void guest_focus(void *ctx, int32_t how)
{
    dlg_form *f = ctx;
    HWND      first = f->ok_btn;
    int       i;
    for (i = 0; i < f->nfields; i++)
        if (f->fields[i].ctl) {
            first = f->fields[i].ctl;
            break;
        }
    /* Back from another tab, the user goes on where they were. */
    if (how == QUEVU_FOCUS_BACKWARD)
        enter(f->cancel_btn);
    else
        enter(how == QUEVU_FOCUS_DIRECT && f->last ? f->last : first);
}

static int32_t guest_key(void *ctx, uint32_t key, uint32_t mods)
{
    dlg_form *f = ctx;
    HWND      h = GetFocus();
    int       i;

    if (mods || (key != QUEVU_KEY_ENTER && key != QUEVU_KEY_ESCAPE))
        return 0;
    for (i = 0; i < f->nfields; i++) {
        field *d = &f->fields[i];
        /* While a list is open both keys are for the list. */
        if (d->kind == DLG_LIST && SendMessageW(d->ctl, CB_GETDROPPEDSTATE, 0, 0))
            return 0;
        /* In a memo Enter starts a line. */
        if (d->kind == DLG_MEMO && key == QUEVU_KEY_ENTER && h == d->ctl)
            return 0;
        if (key == QUEVU_KEY_ENTER && h && h == d->browse) {
            emit(f, DLG_BROWSE, i);
            return 1;
        }
    }
    /* Enter on a button is that button; anywhere else it is OK. */
    emit(f, key == QUEVU_KEY_ESCAPE || h == f->cancel_btn ? DLG_CANCEL : DLG_OK, 0);
    return 1;
}

static void guest_style(void *ctx, const quevu_site *site)
{
    dlg_form *f = ctx;
    take_site(f, site);
    set_fonts(f);
    layout(f);
}

static void guest_destroy(void *ctx)
{
    dlg_form *f = ctx;
    SetWindowLongPtrW(f->box, GWLP_USERDATA, 0);
    DestroyWindow(f->box);
}

void *dlg_form_guest(dlg_form *f)
{
    f->guest.size = sizeof f->guest;
    f->guest.ctx = f;
    f->guest.create = guest_create;
    f->guest.resize = guest_resize;
    f->guest.focus = guest_focus;
    f->guest.key = guest_key;
    f->guest.style = guest_style;
    f->guest.destroy = guest_destroy;
    return &f->guest;
}

/* ---- what the program asks of a form that is open ---- */

static void call_browse(void *ctx, void *window)
{
    dlg_browse *b = ctx;
    dlg_form   *f = b->form;
    field      *d = &f->fields[b->field];
    WCHAR      *start = window_text(d->ctl), *picked;
    WCHAR      *title = dlg_alloc((size_t)(lstrlenW(d->label) + 1) * sizeof *title);
    char       *paths;
    int         i;

    for (i = 0; d->label[i]; i++)
        title[i] = d->label[i] == L'\n' ? L' ' : d->label[i];
    b->failed = FAILED(dlg_run_picker(window, d->kind, 0, title, f->all_files, d->options, d->noptions, start,
                                      &paths));
    if (paths) {
        picked = dlg_widen(paths);
        SetWindowTextW(d->ctl, picked);
        free(picked);
        free(paths);
        SetWindowTextW(f->message, L"");
        layout(f);
        enter(d->ctl);
    }
    free(title);
    free(start);
    attended(f);
}

static void call_complain(void *ctx, void *window)
{
    dlg_complain *c = ctx;
    WCHAR        *text = dlg_widen(c->text);
    (void)window;
    SetWindowTextW(c->form->message, text);
    free(text);
    layout(c->form);
    enter(c->form->fields[c->field].ctl);
    attended(c->form);
}

void *dlg_browse_fn(void)
{
    return (void *)call_browse;
}

void *dlg_complain_fn(void)
{
    return (void *)call_complain;
}
