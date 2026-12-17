/* gtktest.h - see gtktest.go. */
#ifndef GTKTEST_H
#define GTKTEST_H

enum {
    GT_CONTROLS, GT_FOCUSED, GT_TEXT, GT_SET_TEXT, GT_CLICK, GT_KEY, GT_MESSAGE, GT_WIDTH, GT_HEIGHT, GT_IN_SIGHT,
    GT_WHEEL, GT_SCROLLED, GT_RESIZE, GT_MINIMIZE, GT_MINIMIZED, GT_PICKER, GT_PICK, GT_PICKER_FILE, GT_ACCEPT,
    GT_CANCEL
};

typedef struct gt_job {
    int         op, i;
    const char *text;
    int         n;   /* out */
    char       *out; /* out, malloc'ed */
    int         done;
} gt_job;

/* Runs it on the thread of the window and waits. */
void gt_run(gt_job *job);

#endif /* GTKTEST_H */
