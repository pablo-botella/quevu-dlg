/* droidtest.h - what a user does to the forms on Android, for the tests. */
#ifndef DROIDTEST_H
#define DROIDTEST_H

/* What a job does. Controls are numbered from 0, in the order they are seen. */
enum {
    DT_CONTROLS, /* how many controls the form in sight has          */
    DT_FOCUSED,  /* the control with the keyboard, or -1            */
    DT_TEXT,     /* what a control holds or says                    */
    DT_SET_TEXT, /* writes in a control, or chooses in a list       */
    DT_CLICK,    /* presses a button or a check box                 */
    DT_FOCUS,    /* gives the keyboard to a control                 */
    DT_CHECKED,  /* whether a check box is ticked                   */
    DT_KIND,     /* what a control is: text, list, check, button... */
    DT_MESSAGE,  /* what the form complains about                   */
    DT_WIDTH,    /* the width of a control, or of the form with -1  */
    DT_HEIGHT,   /* its height                                      */
    DT_IN_SIGHT, /* whether the whole control can be seen           */
    DT_LINES,    /* the lines of the label of a control             */
    DT_CUT,      /* whether that label is cut short                 */
    DT_TURN,     /* 1 asks for the screen sideways, 0 as it comes   */
    DT_SIDEWAYS, /* whether the screen is sideways                  */
    DT_NIGHT,    /* 1 asks for dark colors, 0 for those of the system; 0 if it cannot */
    DT_DARK,     /* whether the colors are dark                     */
    DT_FORMS,    /* how many forms there are, in sight or not       */
    DT_KEY,      /* presses a key where the keyboard is; 0 if the window has not got it */
    DT_COLORS    /* the line of complaints and the form behind it, "rrggbb rrggbb" */
};

typedef struct dt_job {
    int         op, i;
    const char *text;
    int         n;   /* what was counted or measured */
    char       *out; /* what was read; Go frees it   */
} dt_job;

void *dt_fn(void); /* the quevu_call that does a job */

#endif
