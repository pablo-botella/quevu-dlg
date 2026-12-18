//go:build cgo && !quevu_nogui

/*
 * The hands of the tests on Android. The form in sight is the page of
 * quevu-dlg that is shown; its controls are the views a user acts on, in
 * the order they are seen. What the hands do runs on the thread of the
 * window, as a quevu_call.
 */
#include <android/api-level.h>
#include <jni.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../quevu_guest.h"
#include "droidtest.h"

#define MAX_CONTROLS 64

typedef struct look {
    JNIEnv *e;
    jobject form; /* the ScrollView in sight, or NULL */
    jobject ctl[MAX_CONTROLS];
    int     n;
    int     forms; /* in sight or not */
} look;

static int is(JNIEnv *e, jobject o, const char *name)
{
    jclass c = (*e)->FindClass(e, name);
    int    r = c && (*e)->IsInstanceOf(e, o, c);
    (*e)->DeleteLocalRef(e, c);
    return r;
}

static jmethodID method(JNIEnv *e, jobject o, const char *name, const char *sig)
{
    jclass    c = (*e)->GetObjectClass(e, o);
    jmethodID m = (*e)->GetMethodID(e, c, name, sig);
    (*e)->DeleteLocalRef(e, c);
    return m;
}

static jobject obj(JNIEnv *e, jobject o, const char *name, const char *sig, ...)
{
    va_list ap;
    jobject r;
    va_start(ap, sig);
    r = (*e)->CallObjectMethodV(e, o, method(e, o, name, sig), ap);
    va_end(ap);
    return r;
}

static jint num(JNIEnv *e, jobject o, const char *name, const char *sig, ...)
{
    va_list ap;
    jint    r;
    va_start(ap, sig);
    r = (*e)->CallIntMethodV(e, o, method(e, o, name, sig), ap);
    va_end(ap);
    return r;
}

static int yes(JNIEnv *e, jobject o, const char *name, const char *sig, ...)
{
    va_list  ap;
    jboolean r;
    va_start(ap, sig);
    r = (*e)->CallBooleanMethodV(e, o, method(e, o, name, sig), ap);
    va_end(ap);
    return r != 0;
}

static void none(JNIEnv *e, jobject o, const char *name, const char *sig, ...)
{
    va_list ap;
    va_start(ap, sig);
    (*e)->CallVoidMethodV(e, o, method(e, o, name, sig), ap);
    va_end(ap);
}

/* A text of Java as UTF-8, which JNI's own would mangle past the first plane. */
static char *utf8(JNIEnv *e, jobject s)
{
    jbyteArray b;
    jsize      n;
    char      *out;
    if (!s)
        return strdup("");
    s = obj(e, s, "toString", "()Ljava/lang/String;");
    b = obj(e, s, "getBytes", "(Ljava/lang/String;)[B", (*e)->NewStringUTF(e, "UTF-8"));
    n = (*e)->GetArrayLength(e, b);
    out = malloc((size_t)n + 1);
    (*e)->GetByteArrayRegion(e, b, 0, n, (jbyte *)out);
    out[n] = 0;
    return out;
}

static jstring jtext(JNIEnv *e, const char *s)
{
    jsize      n = (jsize)strlen(s);
    jbyteArray b = (*e)->NewByteArray(e, n);
    jclass     c = (*e)->FindClass(e, "java/lang/String");
    (*e)->SetByteArrayRegion(e, b, 0, n, (const jbyte *)s);
    return (*e)->NewObject(e, c, (*e)->GetMethodID(e, c, "<init>", "([BLjava/lang/String;)V"), b,
                           (*e)->NewStringUTF(e, "UTF-8"));
}

/* Whether a view is the page of a form: its class is Page, in Form. */
static int page(JNIEnv *e, jobject v)
{
    char *name = utf8(e, obj(e, obj(e, v, "getClass", "()Ljava/lang/Class;"), "getName", "()Ljava/lang/String;"));
    int   r = !strcmp(name, "com.quevu.dlg.Form$Page");
    free(name);
    return r;
}

/* Whether a view is one the user acts on. */
static int control(JNIEnv *e, jobject v)
{
    if (is(e, v, "android/widget/EditText") || is(e, v, "android/widget/Spinner") || is(e, v, "android/widget/Button"))
        return 1;
    return is(e, v, "android/widget/TextView") && yes(e, v, "isTextSelectable", "()Z");
}

static void walk(look *l, jobject v, int in_form)
{
    JNIEnv *e = l->e;
    jint    i, n;

    if (page(e, v)) {
        l->forms++;
        if (l->form || !yes(e, v, "isShown", "()Z"))
            return;
        l->form = (*e)->NewGlobalRef(e, v);
        in_form = 1;
    } else if (in_form && l->n < MAX_CONTROLS && control(e, v)) {
        l->ctl[l->n++] = (*e)->NewGlobalRef(e, v);
    }
    /* The children of a list are its rows. */
    if (!is(e, v, "android/view/ViewGroup") || is(e, v, "android/widget/AdapterView"))
        return;
    n = num(e, v, "getChildCount", "()I");
    for (i = 0; i < n; i++) {
        (*e)->PushLocalFrame(e, 16);
        walk(l, obj(e, v, "getChildAt", "(I)Landroid/view/View;", i), in_form);
        (*e)->PopLocalFrame(e, NULL);
    }
}

static const char *kind(JNIEnv *e, jobject v)
{
    if (is(e, v, "android/widget/EditText")) {
        jint t = num(e, v, "getInputType", "()I");
        if ((t & 0xfff) == 0x81) /* text, password */
            return "password";
        if (t & 0x20000) /* many lines */
            return "memo";
        if ((t & 0xf) == 2) /* numbers: with a sign and a point, or bare digits */
            return (t & 0x3000) == 0x3000 ? "number" : "digits";
        return "text";
    }
    if (is(e, v, "android/widget/Spinner"))
        return "list";
    if (is(e, v, "android/widget/CheckBox"))
        return "check";
    if (is(e, v, "android/widget/Button"))
        return "button";
    return "view";
}

static char *text_of(JNIEnv *e, jobject v)
{
    if (is(e, v, "android/widget/Spinner"))
        return utf8(e, obj(e, v, "getSelectedItem", "()Ljava/lang/Object;"));
    return utf8(e, obj(e, v, "getText", "()Ljava/lang/CharSequence;"));
}

static void set_text(JNIEnv *e, jobject v, const char *s)
{
    if (is(e, v, "android/widget/Spinner")) {
        jobject a = obj(e, v, "getAdapter", "()Landroid/widget/SpinnerAdapter;");
        jint    i, n = num(e, a, "getCount", "()I");
        for (i = 0; i < n; i++) {
            char *item = utf8(e, obj(e, a, "getItem", "(I)Ljava/lang/Object;", i));
            int   same = !strcmp(item, s);
            free(item);
            if (same) {
                none(e, v, "setSelection", "(I)V", i);
                return;
            }
        }
        return;
    }
    none(e, v, "setText", "(Ljava/lang/CharSequence;)V", jtext(e, s));
}

/* The label of a control: a check box is its own, the rest have it above. */
static jobject label(JNIEnv *e, jobject v)
{
    jobject parent, before;
    jint    at;
    if (is(e, v, "android/widget/CheckBox"))
        return v;
    parent = obj(e, v, "getParent", "()Landroid/view/ViewParent;");
    at = num(e, parent, "indexOfChild", "(Landroid/view/View;)I", v);
    if (at < 1)
        return NULL;
    before = obj(e, parent, "getChildAt", "(I)Landroid/view/View;", at - 1);
    return is(e, before, "android/widget/TextView") && !control(e, before) ? before : NULL;
}

/* The line of the form, the one a reader of the screen says: shown or not. */
static jobject complaints(look *l)
{
    JNIEnv *e = l->e;
    jobject all = obj(e, l->form, "getChildAt", "(I)Landroid/view/View;", 0);
    jint    i, n = num(e, all, "getChildCount", "()I");
    for (i = 0; i < n; i++) {
        jobject v = obj(e, all, "getChildAt", "(I)Landroid/view/View;", i);
        if (num(e, v, "getAccessibilityLiveRegion", "()I") != 0)
            return v;
    }
    return NULL;
}

static char *message(look *l)
{
    JNIEnv *e = l->e;
    jobject line;
    jint    i;
    for (i = 0; i < l->n; i++) {
        jobject error;
        if (!is(e, l->ctl[i], "android/widget/EditText"))
            continue;
        error = obj(e, l->ctl[i], "getError", "()Ljava/lang/CharSequence;");
        if (error)
            return utf8(e, error);
    }
    line = complaints(l);
    if (line && num(e, line, "getVisibility", "()I") == 0)
        return text_of(e, line);
    return strdup("");
}

static int in_sight(JNIEnv *e, jobject v)
{
    jclass  c = (*e)->FindClass(e, "android/graphics/Rect");
    jobject r = (*e)->NewObject(e, c, (*e)->GetMethodID(e, c, "<init>", "()V"));
    if (!yes(e, v, "getGlobalVisibleRect", "(Landroid/graphics/Rect;)Z", r))
        return 0;
    return num(e, r, "width", "()I") == num(e, v, "getWidth", "()I") &&
           num(e, r, "height", "()I") == num(e, v, "getHeight", "()I");
}

static jobject configuration(JNIEnv *e, jobject activity)
{
    return obj(e, obj(e, activity, "getResources", "()Landroid/content/res/Resources;"), "getConfiguration",
               "()Landroid/content/res/Configuration;");
}

static jint config_field(JNIEnv *e, jobject c, const char *name)
{
    jclass k = (*e)->GetObjectClass(e, c);
    return (*e)->GetIntField(e, c, (*e)->GetFieldID(e, k, name, "I"));
}

/*
 * A key, as a keyboard on the screen sends one: from there on it goes as
 * those of a keyboard with keys, to the window and then to the views; and
 * Tab, if nobody takes it, moves the keyboard. Android does not let a
 * program press keys as the system does, not even in its own windows.
 * Back is not a key there: it is what the system calls.
 */
static void key(JNIEnv *e, jobject activity, int code)
{
    jclass    ic, k, clock;
    jobject   in;
    jmethodID make, send;
    jlong     now;

    if (code == 4) {
        none(e, activity, "onBackPressed", "()V");
        return;
    }
    ic = (*e)->FindClass(e, "android/view/inputmethod/BaseInputConnection");
    in = (*e)->NewObject(e, ic, (*e)->GetMethodID(e, ic, "<init>", "(Landroid/view/View;Z)V"),
                         obj(e, obj(e, activity, "getWindow", "()Landroid/view/Window;"), "getDecorView",
                             "()Landroid/view/View;"),
                         JNI_FALSE);
    send = (*e)->GetMethodID(e, ic, "sendKeyEvent", "(Landroid/view/KeyEvent;)Z");
    k = (*e)->FindClass(e, "android/view/KeyEvent");
    make = (*e)->GetMethodID(e, k, "<init>", "(JJIII)V");
    clock = (*e)->FindClass(e, "android/os/SystemClock");
    now = (*e)->CallStaticLongMethod(e, clock, (*e)->GetStaticMethodID(e, clock, "uptimeMillis", "()J"));
    (*e)->CallBooleanMethod(e, in, send, (*e)->NewObject(e, k, make, now, now, 0, code, 0));
    (*e)->CallBooleanMethod(e, in, send, (*e)->NewObject(e, k, make, now, now, 1, code, 0));
}

static void job(void *ctx, void *window)
{
    dt_job        *j = ctx;
    quevu_android *a = window;
    JNIEnv        *e = a->env;
    jobject        activity = a->activity, v = NULL;
    look           l;
    int            k;

    if (!activity)
        return;
    (*e)->PushLocalFrame(e, 64);
    if (j->op == DT_KEY) {
        /* Without the keyboard the window drops keys, as with a real one. */
        j->n = yes(e, activity, "hasWindowFocus", "()Z");
        if (j->n)
            key(e, activity, j->i);
        goto out;
    }
    memset(&l, 0, sizeof l);
    l.e = e;
    walk(&l, obj(e, obj(e, activity, "getWindow", "()Landroid/view/Window;"), "getDecorView", "()Landroid/view/View;"),
         0);
    if (j->i >= 0 && j->i < l.n)
        v = l.ctl[j->i];
    else if (j->i == -1)
        v = l.form;
    switch (j->op) {
    case DT_CONTROLS:
        j->n = l.n;
        break;
    case DT_FORMS:
        j->n = l.forms;
        break;
    case DT_FOCUSED:
        for (k = 0; k < l.n; k++)
            if (yes(e, l.ctl[k], "isFocused", "()Z"))
                j->n = k;
        break;
    case DT_TEXT:
        if (v)
            j->out = text_of(e, v);
        break;
    case DT_SET_TEXT:
        if (v)
            set_text(e, v, j->text);
        break;
    case DT_CLICK:
        if (v)
            yes(e, v, "performClick", "()Z");
        break;
    case DT_FOCUS:
        if (v)
            j->n = yes(e, v, "requestFocus", "()Z");
        break;
    case DT_CHECKED:
        if (v)
            j->n = yes(e, v, "isChecked", "()Z");
        break;
    case DT_KIND:
        if (v)
            j->out = strdup(kind(e, v));
        break;
    case DT_MESSAGE:
        if (l.form)
            j->out = message(&l);
        break;
    case DT_WIDTH:
        if (v)
            j->n = num(e, v, "getWidth", "()I");
        break;
    case DT_HEIGHT:
        if (v)
            j->n = num(e, v, "getHeight", "()I");
        break;
    case DT_IN_SIGHT:
        if (v)
            j->n = in_sight(e, v);
        break;
    case DT_LINES:
    case DT_CUT: {
        jobject t = v ? label(e, v) : NULL, layout;
        if (!t)
            break;
        j->n = num(e, t, "getLineCount", "()I");
        layout = obj(e, t, "getLayout", "()Landroid/text/Layout;");
        if (j->op == DT_CUT)
            j->n = layout && num(e, layout, "getEllipsisCount", "(I)I", j->n - 1) > 0;
        break;
    }
    case DT_TURN:
        /* Sideways, or as the system says. */
        none(e, activity, "setRequestedOrientation", "(I)V", j->i == 1 ? 0 : -1);
        break;
    case DT_SIDEWAYS:
        j->n = config_field(e, configuration(e, activity), "orientation") == 2;
        break;
    case DT_NIGHT:
        j->n = 0;
        if (android_get_device_api_level() >= 31) {
            jobject m = obj(e, activity, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;",
                            (*e)->NewStringUTF(e, "uimode"));
            /* Dark, or as the system says. */
            none(e, m, "setApplicationNightMode", "(I)V", j->i == 1 ? 2 : 0);
            j->n = 1;
        }
        break;
    case DT_DARK:
        j->n = (config_field(e, configuration(e, activity), "uiMode") & 0x30) == 0x20;
        break;
    case DT_COLORS: {
        jobject line = l.form ? complaints(&l) : NULL;
        jobject back = l.form ? obj(e, l.form, "getBackground", "()Landroid/graphics/drawable/Drawable;") : NULL;
        char    s[32];
        if (!line || !back || !is(e, back, "android/graphics/drawable/ColorDrawable"))
            break;
        snprintf(s, sizeof s, "%06x %06x", (unsigned)num(e, line, "getCurrentTextColor", "()I") & 0xffffffu,
                 (unsigned)num(e, back, "getColor", "()I") & 0xffffffu);
        j->out = strdup(s);
        break;
    }
    }
    /* What Java threw is in the log; the test sees that nothing happened. */
    if ((*e)->ExceptionCheck(e)) {
        (*e)->ExceptionDescribe(e);
        (*e)->ExceptionClear(e);
    }
    for (k = 0; k < l.n; k++)
        (*e)->DeleteGlobalRef(e, l.ctl[k]);
    if (l.form)
        (*e)->DeleteGlobalRef(e, l.form);
    (*e)->PopLocalFrame(e, NULL);
    return;
out:
    if ((*e)->ExceptionCheck(e)) {
        (*e)->ExceptionDescribe(e);
        (*e)->ExceptionClear(e);
    }
    (*e)->PopLocalFrame(e, NULL);
}

void *dt_fn(void)
{
    return (void *)job;
}
