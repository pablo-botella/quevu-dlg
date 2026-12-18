//go:build cgo && !quevu_nogui

/*
 * dlg for Android: the form, with the views of the system. See dlg.h.
 *
 * The views are made and kept in Java, in com.quevu.dlg.Form, which comes
 * in quevu_android.dex; this side keeps it for the tab and speaks for the
 * program. All of it runs on the thread of the window. Strings cross to
 * Java as bytes of UTF-8, which JNI would mangle past the first plane.
 *
 * The pickers are the ones of the system, in com.quevu.dlg.Pick. Android
 * gives no paths: what a picker gives is the name the system has for the
 * file, content://..., which dlg_android_open opens. There is no picker of
 * folders, since what the system gives for one is not a file to open: it
 * answers as a user who cancels, and the field of a folder has no button.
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
    char             *browse;      /* what the button of a file says */
    field            *fields;
    int               nfields;
    const quevu_site *site;
    jobject           view; /* the Form of Java, a global reference, while the tab is there */
};

static JavaVM   *vm;
static jclass    form_class, pick_class;
static jmethodID j_make, j_add, j_option, j_wrap, j_lines, j_start, j_focus, j_key, j_complain, j_idle, j_restyle,
    j_end, j_ask, j_picked, j_pick_ask, j_pick_taken;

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
    (void)all_files;
    f->ok = copy(ok);
    f->browse = copy(browse);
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
    free(f->browse);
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
    jclass                       c, p;

    if (form_class)
        return 1;
    if ((*env)->GetJavaVM(env, &vm) != 0)
        return 0;
    c = (*env)->FindClass(env, "com/quevu/dlg/Form");
    if (threw(env) || !c)
        return 0;
    j_make = (*env)->GetStaticMethodID(env, c, "make", "(JLandroid/view/ViewGroup;[B[B[B)Lcom/quevu/dlg/Form;");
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
    j_ask = (*env)->GetMethodID(env, c, "ask", "(I)Landroid/content/Intent;");
    j_picked = (*env)->GetMethodID(env, c, "picked", "(I[B)V");
    p = (*env)->FindClass(env, "com/quevu/dlg/Pick");
    if (threw(env) || !p) {
        (*env)->DeleteLocalRef(env, c);
        return 0;
    }
    j_pick_ask = (*env)->GetStaticMethodID(env, p, "ask", "(IZ[B)Landroid/content/Intent;");
    j_pick_taken =
        (*env)->GetStaticMethodID(env, p, "taken", "(Landroid/content/Context;Landroid/content/Intent;)[B");
    if (threw(env) || (*env)->RegisterNatives(env, c, natives, 1) != 0) {
        threw(env);
        (*env)->DeleteLocalRef(env, c);
        return 0;
    }
    form_class = (*env)->NewGlobalRef(env, c);
    (*env)->DeleteLocalRef(env, c);
    pick_class = (*env)->NewGlobalRef(env, p);
    (*env)->DeleteLocalRef(env, p);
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
                                          text(env, f->ok), f->cancel ? text(env, f->cancel) : NULL,
                                          text(env, f->browse));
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

/* ---- the pickers of the system ---- */

/* A picker that is on the screen, and the call that waits for it. */
typedef struct asking {
    quevu_android *window;
    uint32_t       call;
    dlg_pick      *pick;   /* a picker by itself, or... */
    dlg_browse    *browse; /* ...the one of a field     */
} asking;

/* The names the user picked, each ending in a zero, or null. */
static jbyteArray names(JNIEnv *env, quevu_android *a, int32_t result, void *intent)
{
    jbyteArray out;
    if (result != -1 || !intent)
        return NULL;
    out = (*env)->CallStaticObjectMethod(env, pick_class, j_pick_taken, (jobject)a->app, (jobject)intent);
    if (threw(env) || !out || !(*env)->GetArrayLength(env, out))
        return NULL;
    return out;
}

static void answered(void *ctx, int32_t result, void *intent)
{
    asking    *s = ctx;
    JNIEnv    *env = here();
    jbyteArray got;
    jsize      n;

    if ((*env)->PushLocalFrame(env, 8) == 0) {
        got = names(env, s->window, result, intent);
        n = got ? (*env)->GetArrayLength(env, got) : 0;
        if (s->pick && got) {
            /* One zero more ends the list. */
            s->pick->paths = alloc((size_t)n + 1);
            (*env)->GetByteArrayRegion(env, got, 0, n, (jbyte *)s->pick->paths);
        }
        if (s->browse && s->browse->form->view) {
            if (got) {
                char      *all = alloc((size_t)n + 1);
                jbyteArray one;
                (*env)->GetByteArrayRegion(env, got, 0, n, (jbyte *)all);
                one = text(env, all);
                free(all);
                (*env)->CallVoidMethod(env, s->browse->form->view, j_picked, (jint)s->browse->field, one);
                threw(env);
            }
            (*env)->CallVoidMethod(env, s->browse->form->view, j_idle);
            threw(env);
        }
        (*env)->PopLocalFrame(env, NULL);
    }
    s->window->release(s->call);
    free(s);
}

/* Opens a picker and waits for it: the call is over when it answers. */
static void ask(quevu_android *a, void *host, jobject intent, dlg_pick *p, dlg_browse *b)
{
    asking *s = alloc(sizeof *s);
    s->window = a;
    s->pick = p;
    s->browse = b;
    s->call = a->hold();
    /* It answers always, and if it cannot open, before it returns. */
    a->start(host, intent, answered, s);
}

/* ---- what the program asks of a form that is open ---- */

static void call_browse(void *ctx, void *window)
{
    dlg_browse    *b = ctx;
    quevu_android *a = window;
    JNIEnv        *env = a->env;
    jobject        intent;
    b->failed = 0;
    if (!b->form->view || (*env)->PushLocalFrame(env, 8) != 0)
        return;
    intent = (*env)->CallObjectMethod(env, b->form->view, j_ask, (jint)b->field);
    if (threw(env) || !intent) {
        b->failed = 1;
        (*env)->CallVoidMethod(env, b->form->view, j_idle);
        threw(env);
    } else {
        ask(a, b->form->site->host, intent, NULL, b);
    }
    (*env)->PopLocalFrame(env, NULL);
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
    dlg_pick      *p = ctx;
    quevu_android *a = window;
    JNIEnv        *env = a->env;
    jbyteArray     patterns;
    jobject        intent;
    size_t         n = 0, at = 0;
    char          *all;
    int            i;

    p->paths = NULL;
    /* What the system gives for a folder is not a file to open. */
    if (p->kind == DLG_FOLDER || !ready(env) || (*env)->PushLocalFrame(env, 8) != 0)
        return;
    for (i = 0; i < p->npatterns; i++)
        n += strlen(p->patterns[i]) + 1;
    all = alloc(n);
    for (i = 0; i < p->npatterns; i++) {
        size_t len = strlen(p->patterns[i]) + 1;
        memcpy(all + at, p->patterns[i], len);
        at += len;
    }
    patterns = (*env)->NewByteArray(env, (jsize)n);
    if (patterns && n)
        (*env)->SetByteArrayRegion(env, patterns, 0, (jsize)n, (const jbyte *)all);
    free(all);
    intent = patterns ? (*env)->CallStaticObjectMethod(env, pick_class, j_pick_ask, (jint)p->kind,
                                                       (jboolean)(p->multi != 0), patterns)
                      : NULL;
    if (!threw(env) && intent)
        ask(a, NULL, intent, p, NULL);
    (*env)->PopLocalFrame(env, NULL);
}

/* ---- a file of the system, opened ---- */

/* What Java threw, said in *err, and forgotten. */
static void said(JNIEnv *env, char **err)
{
    jthrowable t = (*env)->ExceptionOccurred(env);
    jstring    s;
    if (!t)
        return;
    (*env)->ExceptionClear(env);
    s = (*env)->CallObjectMethod(
        env, t, (*env)->GetMethodID(env, (*env)->GetObjectClass(env, t), "toString", "()Ljava/lang/String;"));
    if (!(*env)->ExceptionCheck(env) && s) {
        const char *c = (*env)->GetStringUTFChars(env, s, NULL);
        if (c) {
            *err = copy(c);
            (*env)->ReleaseStringUTFChars(env, s, c);
        }
    }
    (*env)->ExceptionClear(env);
}

int dlg_android_open(const char *name, const char *mode, char **err)
{
    void   *app = NULL;
    JavaVM *jvm = quevu_android_java(&app);
    JNIEnv *env = NULL;
    int     fd = -1, came = 0;
    jclass  c;
    jobject uri, resolver, file;

    *err = NULL;
    if (!jvm || !app)
        return -1;
    if ((*jvm)->GetEnv(jvm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) {
        if ((*jvm)->AttachCurrentThread(jvm, &env, NULL) != JNI_OK)
            return -1;
        came = 1;
    }
    if ((*env)->PushLocalFrame(env, 16) == 0) {
        c = (*env)->FindClass(env, "android/net/Uri");
        uri = (*env)->CallStaticObjectMethod(
            env, c, (*env)->GetStaticMethodID(env, c, "parse", "(Ljava/lang/String;)Landroid/net/Uri;"),
            (*env)->NewStringUTF(env, name));
        c = (*env)->FindClass(env, "android/content/Context");
        resolver = (*env)->CallObjectMethod(
            env, (jobject)app,
            (*env)->GetMethodID(env, c, "getContentResolver", "()Landroid/content/ContentResolver;"));
        c = (*env)->FindClass(env, "android/content/ContentResolver");
        file = (*env)->CallObjectMethod(
            env, resolver,
            (*env)->GetMethodID(env, c, "openFileDescriptor",
                                "(Landroid/net/Uri;Ljava/lang/String;)Landroid/os/ParcelFileDescriptor;"),
            uri, (*env)->NewStringUTF(env, mode));
        if (!(*env)->ExceptionCheck(env) && file) {
            c = (*env)->FindClass(env, "android/os/ParcelFileDescriptor");
            fd = (*env)->CallIntMethod(env, file, (*env)->GetMethodID(env, c, "detachFd", "()I"));
        }
        if ((*env)->ExceptionCheck(env)) {
            fd = -1;
            said(env, err);
        }
        (*env)->PopLocalFrame(env, NULL);
    }
    if (came)
        (*jvm)->DetachCurrentThread(jvm);
    return fd;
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
