package com.quevu.dlg;

import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.GradientDrawable;
import android.text.InputType;
import android.text.TextUtils;
import android.text.method.DigitsKeyListener;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;

/**
 * A form of quevu-dlg on Android: the views of its fields, in the place of
 * a tab. dlg_android.c makes it and speaks for the program, and all of it
 * runs on the thread of the window. What the kinds of field and the events
 * are is in dlg.h.
 *
 * A phone is narrow: each label goes above its field, and the form scrolls
 * up and down. The keyboard of the system is the one of each field, and
 * its key to go on takes the user to the next one.
 */
final class Form {
    // The kinds of field and what the form emits, as in dlg.h.
    private static final int NOTE = 0, TEXT = 1, NUMBER = 2, PASSWORD = 3, CHECK = 4, LIST = 5, MEMO = 6, VIEW = 7,
            FILE = 8, SAVE = 9, FOLDER = 10;
    private static final int OK = 1, CANCEL = 2, BROWSE = 3;
    // Keys, as in quevu_guest.h.
    private static final int KEY_ENTER = 1, KEY_ESCAPE = 2, KEY_BACK = 6;

    private static final class Field {
        final int kind;
        final String label, value;
        final ArrayList<String> options = new ArrayList<>();
        boolean wrap;
        int lines;
        View ctl; // what is filled in or read; null in a note

        Field(int kind, String label, String value) {
            this.kind = kind;
            this.label = label;
            this.value = value;
        }
    }

    /** The place of the fields: it scrolls up and down. */
    private static final class Page extends ScrollView {
        Page(Context c) {
            super(c);
        }
    }

    private long form; // the dlg_form of C, until the tab is over
    private final ViewGroup parent;
    private final String ok, cancel; // cancel is null with one button
    private final String browse;     // what the button of a file says
    private final ArrayList<Field> fields = new ArrayList<>();
    private ScrollView root;
    private TextView message;
    private Button okButton, cancelButton; // no cancelButton with one button
    private View last;    // what had the keyboard, for when the tab is back
    private boolean busy; // an event is with the program, which says when it is done

    private static native void emit(long form, int op, byte[] data);

    private Form(long form, ViewGroup parent, String ok, String cancel, String browse) {
        this.browse = browse;
        this.form = form;
        this.parent = parent;
        this.ok = ok;
        this.cancel = cancel;
    }

    static Form make(long form, ViewGroup parent, byte[] ok, byte[] cancel, byte[] browse) {
        return new Form(form, parent, text(ok), cancel == null ? null : text(cancel), text(browse));
    }

    void add(int kind, byte[] label, byte[] value) {
        fields.add(new Field(kind, text(label), text(value)));
    }

    void option(byte[] text) {
        fields.get(fields.size() - 1).options.add(text(text));
    }

    void wrap() {
        fields.get(fields.size() - 1).wrap = true;
    }

    void lines(int n) {
        fields.get(fields.size() - 1).lines = n;
    }

    /** Puts the form in its place, with the values it was opened with. */
    void start() {
        String[] values = new String[fields.size()];
        for (int i = 0; i < values.length; i++)
            values[i] = fields.get(i).value;
        build(values);
    }

    /* ---- the views ---- */

    private int dp(int n) {
        return Math.round(n * parent.getResources().getDisplayMetrics().density);
    }

    private int themed(int attr) {
        TypedValue v = new TypedValue();
        Context c = parent.getContext();
        c.getTheme().resolveAttribute(attr, v, true);
        return v.resourceId != 0 ? c.getColor(v.resourceId) : v.data;
    }

    private void build(String[] values) {
        Context c = parent.getContext();
        root = new Page(c);
        root.setFillViewport(true);
        // With a background, what a field draws beyond itself (the ripple
        // and the arrow of a list) stays inside the form when it scrolls.
        root.setBackgroundColor(themed(android.R.attr.colorBackground));
        LinearLayout all = new LinearLayout(c);
        all.setOrientation(LinearLayout.VERTICAL);
        all.setPadding(dp(16), dp(8), dp(16), dp(16));
        root.addView(all, new ViewGroup.LayoutParams(-1, -2));

        int lastLine = -1; // the last field of one line: its key to go on is the one to finish
        for (int i = 0; i < fields.size(); i++) {
            int k = fields.get(i).kind;
            if (k == TEXT || k == NUMBER || k == PASSWORD || k >= FILE)
                lastLine = i;
        }
        View.OnFocusChangeListener watch = new View.OnFocusChangeListener() {
            @Override
            public void onFocusChange(View v, boolean has) {
                if (has)
                    last = v;
            }
        };
        for (int i = 0; i < fields.size(); i++) {
            Field d = fields.get(i);
            d.ctl = null;
            if (d.kind == NOTE) {
                TextView note = new TextView(c);
                note.setText(d.label);
                note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
                note.setTextColor(themed(android.R.attr.textColorPrimary));
                all.addView(note, row(-1, -2, 8));
                continue;
            }
            if (d.kind == CHECK) {
                CheckBox b = new CheckBox(c);
                b.setText(d.label);
                b.setChecked(values[i].equals("true"));
                oneLine(b, d.wrap);
                d.ctl = b;
                all.addView(b, row(-1, -2, 8));
            } else {
                if (!d.label.isEmpty()) {
                    TextView l = new TextView(c);
                    l.setText(d.label);
                    l.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
                    l.setTextColor(themed(android.R.attr.textColorSecondary));
                    oneLine(l, d.wrap);
                    all.addView(l, row(-1, -2, 12));
                    d.ctl = control(c, d, values[i], i == lastLine);
                    d.ctl.setId(View.generateViewId());
                    l.setLabelFor(d.ctl.getId());
                } else {
                    d.ctl = control(c, d, values[i], i == lastLine);
                }
                // What is long shows its lines, and takes the place the rest
                // of the form leaves free; what does not fit scrolls inside.
                boolean tall = d.kind == MEMO || d.kind == VIEW;
                LinearLayout.LayoutParams p = row(-1, tall ? least(d) : -2, 2);
                if (tall)
                    p.weight = 1;
                all.addView(d.ctl, p);
                // A file is picked with the picker of the system. A folder is
                // not: what the system gives for one is not a file to open.
                if (d.kind == FILE || d.kind == SAVE) {
                    final int at = i;
                    Button b = new Button(c);
                    b.setText(browse);
                    b.setContentDescription(browse + " " + d.label);
                    b.setOnClickListener(new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            if (form == 0 || busy)
                                return;
                            busy = true;
                            emit(form, BROWSE + at, new byte[0]);
                        }
                    });
                    b.setOnFocusChangeListener(watch);
                    LinearLayout.LayoutParams bp = row(-2, -2, 2);
                    bp.gravity = Gravity.END;
                    all.addView(b, bp);
                }
            }
            d.ctl.setOnFocusChangeListener(watch);
        }

        message = new TextView(c);
        message.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        // A red that can be read: dark on light colors, light on dark ones.
        boolean dark = Color.luminance(themed(android.R.attr.colorBackground)) < 0.5f;
        message.setTextColor(dark ? Color.rgb(0xff, 0x8a, 0x80) : Color.rgb(0xc0, 0x1c, 0x28));
        message.setVisibility(View.GONE);
        // A reader of the screen says it as soon as it changes.
        message.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        all.addView(message, row(-1, -2, 12));

        LinearLayout buttons = new LinearLayout(c);
        buttons.setOrientation(LinearLayout.HORIZONTAL);
        buttons.setGravity(Gravity.END);
        cancelButton = null;
        if (cancel != null) {
            cancelButton = new Button(c);
            cancelButton.setText(cancel);
            cancelButton.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    send(CANCEL);
                }
            });
            cancelButton.setOnFocusChangeListener(watch);
            buttons.addView(cancelButton, new LinearLayout.LayoutParams(-2, -2));
        }
        okButton = new Button(c);
        okButton.setText(ok);
        okButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                send(OK);
            }
        });
        okButton.setOnFocusChangeListener(watch);
        buttons.addView(okButton, new LinearLayout.LayoutParams(-2, -2));
        all.addView(buttons, row(-1, -2, 12));

        parent.addView(root, new ViewGroup.LayoutParams(-1, -1));
    }

    private LinearLayout.LayoutParams row(int width, int height, int top) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(width, height);
        p.topMargin = dp(top);
        return p;
    }

    /** One line, cut short where its place ends, or the lines it needs. */
    private static void oneLine(TextView t, boolean wrap) {
        if (wrap)
            return;
        t.setSingleLine(true);
        t.setEllipsize(TextUtils.TruncateAt.END);
    }

    /** The height of the fewest lines of a memo or a view. */
    private static int least(Field d) {
        TextView t = (TextView) d.ctl;
        return t.getLineHeight() * Math.max(d.lines, 1) + t.getPaddingTop() + t.getPaddingBottom();
    }

    /** What is filled in, for a field that is not a note nor a check box. */
    private View control(Context c, Field d, String value, boolean finishes) {
        if (d.kind == LIST) {
            Spinner s = new Spinner(c);
            ArrayAdapter<String> a = new ArrayAdapter<>(c, android.R.layout.simple_spinner_item, d.options);
            a.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
            s.setAdapter(a);
            int at = d.options.indexOf(value);
            if (at >= 0)
                s.setSelection(at);
            return s;
        }
        if (d.kind == VIEW) {
            TextView v = new TextView(c);
            v.setText(value);
            v.setTextIsSelectable(true);
            v.setTextColor(themed(android.R.attr.textColorPrimary));
            v.setPadding(dp(8), dp(6), dp(8), dp(6));
            v.setBackground(frame());
            v.setVerticalScrollBarEnabled(true);
            scrollsAlone(v);
            return v;
        }
        EditText e = new EditText(c);
        switch (d.kind) {
            case NUMBER:
                // A duration has letters: it gets a keyboard with them.
                if (numeric(value)) {
                    e.setKeyListener(DigitsKeyListener.getInstance("0123456789-+."));
                    // The listener asks for a keyboard of bare digits: this
                    // one has a sign and a point too. The listener stays, and
                    // with it the point, in any language.
                    e.setRawInputType(InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_FLAG_SIGNED
                            | InputType.TYPE_NUMBER_FLAG_DECIMAL);
                } else
                    e.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
                break;
            case PASSWORD:
                e.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
                break;
            case MEMO:
                e.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE
                        | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
                e.setGravity(Gravity.TOP | Gravity.START);
                e.setVerticalScrollBarEnabled(true);
                scrollsAlone(e);
                break;
            case FILE:
            case SAVE:
            case FOLDER:
                e.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
                break;
            default:
                e.setInputType(InputType.TYPE_CLASS_TEXT);
        }
        e.setText(value);
        if (d.kind != MEMO)
            e.setImeOptions((finishes ? EditorInfo.IME_ACTION_DONE : EditorInfo.IME_ACTION_NEXT)
                    | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        return e;
    }

    /** Whether a number written so is typed with the keyboard of numbers. */
    private static boolean numeric(String s) {
        return s.matches("[-+]?[0-9]*\\.?[0-9]*");
    }

    private GradientDrawable frame() {
        GradientDrawable g = new GradientDrawable();
        g.setStroke(dp(1), themed(android.R.attr.textColorSecondary));
        g.setCornerRadius(dp(2));
        return g;
    }

    /** A text that scrolls inside the form moves itself, not the form, while it can. */
    private static void scrollsAlone(View v) {
        v.setOnTouchListener(new View.OnTouchListener() {
            @Override
            public boolean onTouch(View v, MotionEvent ev) {
                if (ev.getActionMasked() == MotionEvent.ACTION_DOWN)
                    v.getParent().requestDisallowInterceptTouchEvent(v.canScrollVertically(1) || v.canScrollVertically(-1));
                return false;
            }
        });
    }

    /* ---- events ---- */

    /** What a field holds. What has no value gives an empty text. */
    private static String valueOf(Field d) {
        switch (d.kind) {
            case NOTE:
            case VIEW:
                return "";
            case CHECK:
                return ((CheckBox) d.ctl).isChecked() ? "true" : "false";
            case LIST: {
                Object o = ((Spinner) d.ctl).getSelectedItem();
                return o == null ? "" : o.toString();
            }
            default:
                return ((EditText) d.ctl).getText().toString();
        }
    }

    /**
     * Sends an event to the program, which attends to one at a time: until
     * it is done with it, what the user does is dropped. After OK that is
     * when the form complains. After an OK that is good, or Cancel, it is
     * never: the tab goes.
     */
    private void send(int op) {
        if (form == 0 || busy)
            return;
        busy = true;
        byte[] data = new byte[0];
        if (op == OK) {
            say("");
            StringBuilder all = new StringBuilder();
            for (Field d : fields) {
                if (d.ctl instanceof EditText)
                    ((EditText) d.ctl).setError(null);
                all.append(valueOf(d)).append('\0');
            }
            data = bytes(all.toString());
        }
        emit(form, op, data);
    }

    private void say(String text) {
        message.setText(text);
        message.setVisibility(text.isEmpty() ? View.GONE : View.VISIBLE);
    }

    /* ---- what the window and the program ask ---- */

    /** The keyboard is for the form: the user goes on where they were. */
    void focus() {
        if (root == null)
            return;
        if (last != null && last.isAttachedToWindow() && last.requestFocus())
            return;
        for (Field d : fields)
            if (d.ctl != null && d.ctl.requestFocus())
                return;
        okButton.requestFocus();
    }

    /**
     * A key for the form: 1 if it was used. Back and Escape cancel, or
     * press the one button there is. Enter starts a line in a memo, is the
     * button it is on, and anywhere else OK.
     */
    int key(int k, int mods) {
        if (root == null)
            return 0;
        if (k == KEY_BACK || k == KEY_ESCAPE && mods == 0) {
            send(cancelButton != null ? CANCEL : OK);
            return 1;
        }
        if (k != KEY_ENTER || mods != 0)
            return 0;
        View h = root.findFocus();
        for (Field d : fields)
            if (d.kind == MEMO && d.ctl == h)
                return 0;
        send(cancelButton != null && h == cancelButton ? CANCEL : OK);
        return 1;
    }

    /** What is wrong with a field, next to it, and the keyboard there. */
    void complain(int at, byte[] text) {
        busy = false;
        if (root == null)
            return;
        String s = text(text);
        View v = fields.get(at).ctl;
        if (v instanceof EditText) {
            v.requestFocus();
            ((EditText) v).setError(s);
        } else {
            say(s);
            if (v != null)
                v.requestFocus();
        }
    }

    /** What to ask the system with for the file of a field. */
    Intent ask(int at) {
        Field d = fields.get(at);
        StringBuilder patterns = new StringBuilder();
        for (String p : d.options)
            patterns.append(p).append((char) 0);
        return Pick.ask(d.kind, false, bytes(patterns.toString()));
    }

    /** The file the user picked for a field, written in it. */
    void picked(int at, byte[] name) {
        View v = root == null ? null : fields.get(at).ctl;
        if (v instanceof EditText) {
            ((EditText) v).setError(null);
            ((EditText) v).setText(text(name));
        }
    }

    /** The program is done with the event it had. */
    void idle() {
        busy = false;
    }

    /**
     * The colors or the size of the letters changed: the views are made
     * again, with what the user had written and where the keyboard was.
     */
    void restyle() {
        if (root == null)
            return;
        int n = fields.size();
        String[] values = new String[n];
        CharSequence[] errors = new CharSequence[n];
        int focused = -1, y = root.getScrollY();
        // When a new screen comes, what had the keyboard is not on any.
        View h = root.findFocus();
        if (h == null)
            h = last;
        for (int i = 0; i < n; i++) {
            Field d = fields.get(i);
            values[i] = d.kind == VIEW ? d.value : d.kind == NOTE ? "" : valueOf(d);
            if (d.ctl instanceof EditText)
                errors[i] = ((EditText) d.ctl).getError();
            if (d.ctl != null && d.ctl == h)
                focused = i;
        }
        boolean onOk = h == okButton, onCancel = cancelButton != null && h == cancelButton;
        String said = message.getText().toString();
        parent.removeView(root);
        last = null;
        build(values);
        say(said);
        for (int i = 0; i < n; i++)
            if (errors[i] != null)
                ((EditText) fields.get(i).ctl).setError(errors[i]);
        if (focused >= 0)
            fields.get(focused).ctl.requestFocus();
        else if (onOk)
            okButton.requestFocus();
        else if (onCancel)
            cancelButton.requestFocus();
        final int at = y;
        root.post(new Runnable() {
            @Override
            public void run() {
                if (root == null)
                    return;
                root.scrollTo(0, at);
                // With bigger letters, what has the keyboard may have gone down.
                View f = root.findFocus();
                if (f != null)
                    f.requestRectangleOnScreen(new Rect(0, 0, f.getWidth(), f.getHeight()), true);
            }
        });
    }

    /** The tab is over: nothing is sent after this. */
    void end() {
        form = 0;
        if (root != null) {
            parent.removeView(root);
            root = null;
        }
    }

    private static String text(byte[] b) {
        return new String(b, StandardCharsets.UTF_8);
    }

    private static byte[] bytes(String s) {
        return s.getBytes(StandardCharsets.UTF_8);
    }
}
