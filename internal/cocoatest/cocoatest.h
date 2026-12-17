/* cocoatest.h - see cocoatest.go. */
#ifndef COCOATEST_H
#define COCOATEST_H

enum {
    CT_CONTROLS, CT_FOCUSED, CT_TEXT, CT_SET_TEXT, CT_CLICK, CT_KEY, CT_COMMAND, CT_MESSAGE, CT_HEIGHT, CT_WIDTH,
    CT_IN_SIGHT, CT_RESIZE, CT_PICKER, CT_CANCEL
};

typedef struct ct_job {
    int         op, i;
    const char *text;
    int         n;   /* out */
    char       *out; /* out, malloc'ed */
} ct_job;

/* Runs it on the thread of the window and waits. */
void ct_run(ct_job *job);

#endif /* COCOATEST_H */
