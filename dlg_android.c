//go:build cgo && !quevu_nogui

/*
 * dlg for Android: the form, with the views of the system. See dlg.h.
 *
 * The views are made and kept in Java, in com.quevu.dlg.Form, which comes
 * in quevu_android.dex; this side keeps it for the tab and speaks for the
 * program. All of it runs on the thread of the window. Strings cross to
 * Java as bytes of UTF-8, which JNI would mangle past the first plane.
 *
 * There are no pickers yet: Android gives no paths, and what a picker
 * gives there is still to be decided. A picker answers as a user who
 * cancels, and the fields of files and folders have no button.
 */
#include <jni.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "dlg.h"
#include "quevu_guest.h"

static void *alloc(size_t n)
{
    void *p = calloc(1, n ? n : 1);
    if (!p)
        abort();
    return p;
}

static void *grow(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p)
        abort();
    return p;
}

static char *copy(const char *s)
{
    size_t n = strlen(s ? s : "") + 1;
    char  *out = alloc(n);
    memcpy(out, s ? s : "", n);
    return out;
}

typedef struct field {
    int    kind;
    char  *label, *value;
    char **options;
    int    noptions;
    int    wrap, lines;
} field;

struct dlg_form {
    quevu_guest       guest;
    char             *ok, *cancel; /* cancel is null with one button */
    field            *fields;
    int               nfields;
    const quevu_site *site;
    jobject           view; /* the Form of Java, a global reference, while the tab is there */
};

static JavaVM   *vm;
static jclass    form_class;
static jmethodID j_make, j_add, j_option, j_wrap, j_lines, j_start, j_focus, j_key, j_complain, j_idle, j_restyle,
    j_end;

static JNIEnv *here(void)
{
    JNIEnv *env = NULL;
    (*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6);
    return env;
}

static jbyteArray text(JNIEnv *env, const char *s)
{
    jsize      n = (jsize)strlen(s);
    jbyteArray a = (*env)->NewByteArray(env, n);
    if (a && n)
        (*env)->SetByteArrayRegion(env, a, 0, n, (const jbyte *)s);
    return a;
}

/* Java does not throw at C: what it threw is forgotten here. */
static int threw(JNIEnv *env)
{
    if (!(*env)->ExceptionCheck(env))
        return 0;
    (*env)->ExceptionDescribe(env);
    (*env)->ExceptionClear(env);
    return 1;
}

/* ---- the form, before the window ---- */

dlg_form *dlg_form_new(const char *ok, const char *cancel, const char *browse, const char *all_files)
{
    dlg_form *f = alloc(sizeof *f);
    (void)browse, (void)all_files;
    f->ok = copy(ok);
    f->cancel = cancel ? copy(cancel) : NULL;
    return f;
}

void dlg_form_add(dlg_form *f, int kind, const char *label, const char *value)
{
    field *d;
    f->fields = grow(f->fields, (size_t)(f->nfields + 1) * sizeof *f->fields);
    d = &f->fields[f->nfields++];
    memset(d, 0, sizeof *d);
    d->kind = kind;
    d->label = copy(label);
    d->value = copy(value);
}

void dlg_form_option(dlg_form *f, const char *text)
{
    field *d = &f->fields[f->nfields - 1];
    d->options = grow(d->options, (size_t)(d->noptions + 1) * sizeof *d->options);
    d->options[d->noptions++] = copy(text);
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
    free(f);
}

/* ---- what the form says ---- */

static void JNICALL n_emit(JNIEnv *env, jclass cls, jlong p, jint op, jbyteArray data)
{
    dlg_form *f = (dlg_form *)(intptr_t)p;
    jsize     n = data ? (*env)->GetArrayLength(env, data) : 0;
    jbyte    *bytes = n ? (*env)->GetByteArrayElements(env, data, NULL) : NULL;
    (void)cls;
    f->site->emit(f->site->host, (uint32_t)op, bytes, (uint32_t)n);
    if (bytes)
        (*env)->ReleaseByteArrayElements(env, data, bytes, JNI_ABORT);
}

/* The class of the form and the ways to it, the first time. */
static int ready(JNIEnv *env)
{
    static const JNINativeMethod natives[] = {{"emit", "(JI[B)V", (void *)n_emit}};
    jclass                       c;

    if (form_class)
        return 1;
    if ((*env)->GetJavaVM(env, &vm) != 0)
        return 0;
    c = (*env)->FindClass(env, "com/quevu/dlg/Form");
    if (threw(env) || !c)
        return 0;
    j_make = (*env)->GetStaticMethodID(env, c, "make", "(JLandroid/view/ViewGroup;[B[B)Lcom/quevu/dlg/Form;");
    j_add = (*env)->GetMethodID(env, c, "add", "(I[B[B)V");
    j_option = (*env)->GetMethodID(env, c, "option", "([B)V");
    j_wrap = (*env)->GetMethodID(env, c, "wrap", "()V");
    j_lines = (*env)->GetMethodID(env, c, "lines", "(I)V");
    j_start = (*env)->GetMethodID(env, c, "start", "()V");
    j_focus = (*env)->GetMethodID(env, c, "focus", "()V");
    j_key = (*env)->GetMethodID(env, c, "key", "(II)I");
    j_complain = (*env)->GetMethodID(env, c, "complain", "(I[B)V");
    j_idle = (*env)->GetMethodID(env, c, "idle", "()V");
    j_restyle = (*env)->GetMethodID(env, c, "restyle", "()V");
    j_end = (*env)->GetMethodID(env, c, "end", "()V");
    if (threw(env) || (*env)->RegisterNatives(env, c, natives, 1) != 0) {
        threw(env);
        (*env)->DeleteLocalRef(env, c);
        return 0;
    }
    form_class = (*env)->NewGlobalRef(env, c);
    (*env)->DeleteLocalRef(env, c);
    return 1;
}

/* ---- the guest ---- */

static int32_t guest_create(void *ctx, const quevu_site *site)
{
    dlg_form      *f = ctx;
    quevu_android *a = site->window;
    JNIEnv        *env = a->env;
    jobject        view;
    int            i, k, bad;

    /* A window too old to hear what the user does. */
    if (site->size < offsetof(quevu_site, emit) + sizeof site->emit)
        return -1;
    if (!ready(env))
        return -1;
    f->site = site;
    if ((*env)->PushLocalFrame(env, 16) != 0)
        return -1;
    view = (*env)->CallStaticObjectMethod(env, form_class, j_make, (jlong)(intptr_t)f, (jobject)site->parent,
                                          text(env, f->ok), f->cancel ? text(env, f->cancel) : NULL);
    bad = threw(env) || !view;
    for (i = 0; !bad && i < f->nfields; i++) {
        field *d = &f->fields[i];
        if ((*env)->PushLocalFrame(env, 8) != 0) {
            bad = 1;
            break;
        }
        (*env)->CallVoidMethod(env, view, j_add, (jint)d->kind, text(env, d->label), text(env, d->value));
        for (k = 0; k < d->noptions; k++)
            (*env)->CallVoidMethod(env, view, j_option, text(env, d->options[k]));
        if (d->wrap)
            (*env)->CallVoidMethod(env, view, j_wrap);
        if (d->lines)
            (*env)->CallVoidMethod(env, view, j_lines, (jint)d->lines);
        bad = threw(env);
        (*env)->PopLocalFrame(env, NULL);
    }
    if (!bad) {
        (*env)->CallVoidMethod(env, view, j_start);
        bad = threw(env);
    }
    view = (*env)->PopLocalFrame(env, bad ? NULL : view);
    if (!view)
        return -1;
    f->view = (*env)->NewGlobalRef(env, view);
    (*env)->DeleteLocalRef(env, view);
    return 0;
}

static void guest_focus(void *ctx, int32_t how)
{
    dlg_form *f = ctx;
    JNIEnv   *env = here();
    (void)how;
    (*env)->CallVoidMethod(env, f->view, j_focus);
    threw(env);
}

static int32_t guest_key(void *ctx, uint32_t key, uint32_t mods)
{
    dlg_form *f = ctx;
    JNIEnv   *env = here();
    jint      used = (*env)->CallIntMethod(env, f->view, j_key, (jint)key, (jint)mods);
    return threw(env) ? 0 : used;
}

/* The colors or the letters changed: the views are made again. */
static void guest_style(void *ctx, const quevu_site *site)
{
    dlg_form *f = ctx;
    JNIEnv   *env = here();
    (void)site;
    (*env)->CallVoidMethod(env, f->view, j_restyle);
    threw(env);
}

static void guest_destroy(void *ctx)
{
    dlg_form *f = ctx;
    JNIEnv   *env = here();
    (*env)->CallVoidMethod(env, f->view, j_end);
    threw(env);
    (*env)->DeleteGlobalRef(env, f->view);
    f->view = NULL;
}

void *dlg_form_guest(dlg_form *f)
{
    f->guest.size = sizeof f->guest;
    f->guest.ctx = f;
    f->guest.create = guest_create;
    f->guest.focus = guest_focus;
    f->guest.key = guest_key;
    f->guest.style = guest_style;
    f->guest.destroy = guest_destroy;
    return &f->guest;
}

/* ---- what the program asks of a form that is open ---- */

static void call_browse(void *ctx, void *window)
{
    dlg_browse    *b = ctx;
    quevu_android *a = window;
    JNIEnv        *env = a->env;
    b->failed = 1;
    if (!b->form->view)
        return;
    (*env)->CallVoidMethod(env, b->form->view, j_idle);
    threw(env);
}

static void call_complain(void *ctx, void *window)
{
    dlg_complain  *c = ctx;
    quevu_android *a = window;
    JNIEnv        *env = a->env;
    jbyteArray     t;
    if (!c->form->view || (*env)->PushLocalFrame(env, 4) != 0)
        return;
    t = text(env, c->text);
    (*env)->CallVoidMethod(env, c->form->view, j_complain, (jint)c->field, t);
    threw(env);
    (*env)->PopLocalFrame(env, NULL);
}

static void call_pick(void *ctx, void *window)
{
    dlg_pick *p = ctx;
    (void)window;
    p->paths = NULL;
}

void *dlg_browse_fn(void)
{
    return (void *)call_browse;
}

void *dlg_complain_fn(void)
{
    return (void *)call_complain;
}

void *dlg_pick_fn(void)
{
    return (void *)call_pick;
}
