/*
 * dlg.h - a form that lives in a tab of the window, and the pickers of
 * files and folders.
 *
 * Texts are UTF-8 both ways. Everything the user does leaves as an event
 * that dlg_form_wait returns: nothing here calls back into Go.
 *
 * A form is built by one thread, then given to the window as a guest, and
 * from then on:
 *
 * - dlg_form_wait, dlg_form_end and dlg_form_value are for the program,
 *   which waits for the user;
 * - what dlg_browse_fn, dlg_complain_fn and dlg_pick_fn return is a
 *   quevu_call, for the thread of the window.
 */
#ifndef DLG_H
#define DLG_H

#include <stdint.h>

/* The kinds of field, in the order of field.go. */
enum {
    DLG_NOTE,
    DLG_TEXT,
    DLG_NUMBER,
    DLG_PASSWORD,
    DLG_CHECK, /* its value is "true" or "false" */
    DLG_LIST,
    DLG_MEMO, /* its lines end in \r\n */
    DLG_VIEW, /* a memo to read, with no value */
    DLG_FILE,
    DLG_SAVE,
    DLG_FOLDER
};

/* What dlg_form_wait returns. */
enum {
    DLG_END,    /* the tab is over: the form can be freed   */
    DLG_OK,     /* dlg_form_value has what the user left    */
    DLG_CANCEL,
    DLG_BROWSE  /* the button of a field: run dlg_browse_fn */
};

typedef struct dlg_form dlg_form;

dlg_form *dlg_form_new(const char *ok, const char *cancel, const char *browse, const char *all_files);
void      dlg_form_add(dlg_form *f, int kind, const char *label, const char *value);
/* A choice of the list just added, or a pattern of the file just added. */
void      dlg_form_option(dlg_form *f, const char *text);
/* The label of the field just added takes the lines it needs, not one. */
void      dlg_form_wrap(dlg_form *f);
/* The fewest lines to show of the memo or view just added. */
void      dlg_form_lines(dlg_form *f, int lines);
/* The quevu_guest to open the tab with. */
void     *dlg_form_guest(dlg_form *f);

/*
 * Waits for the user. After an event the form takes no other until the
 * next call, so what dlg_form_value returns stands still. field is the
 * one a DLG_BROWSE is about.
 */
int         dlg_form_wait(dlg_form *f, int *field);
/* Says that the tab is over, however it ended. */
void        dlg_form_end(dlg_form *f);
/* What a field had when OK was pressed; null if nothing was chosen. */
const char *dlg_form_value(const dlg_form *f, int field);
void        dlg_form_free(dlg_form *f);

/* Opens the picker of a field and puts in it what the user picks. */
typedef struct dlg_browse {
    dlg_form *form;
    int       field;
    int       failed; /* out: there was no picker to show */
} dlg_browse;
void *dlg_browse_fn(void);

/* Says what is wrong with a field and takes the user to it. */
typedef struct dlg_complain {
    dlg_form   *form;
    int         field;
    const char *text;
} dlg_complain;
void *dlg_complain_fn(void);

/* A picker by itself. */
typedef struct dlg_pick {
    int          kind; /* DLG_FILE, DLG_SAVE or DLG_FOLDER */
    int          multi;
    const char  *title;
    const char  *all_files;
    char       **patterns;
    int          npatterns;
    /* out: malloc'ed; every path ends in a zero and the list in another.
     * Null if the user canceled. */
    char        *paths;
} dlg_pick;
void *dlg_pick_fn(void);

#endif /* DLG_H */
