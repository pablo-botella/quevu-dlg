package dlg

import (
	"slices"
	"testing"
	"time"
)

// The type of the variable decides the control, what it opens with and
// what is taken for an answer.
func TestTheVariableDecides(t *testing.T) {
	type method string
	var (
		s        = "text"
		m        = method("PATCH")
		n        = 42
		small    = int8(1)
		u        = uint16(7)
		x        = 1.5
		d        = 90 * time.Second
		b        = true
		none     string
		notes    = "one\ntwo"
		unsigned uint
	)
	for _, c := range []struct {
		f             Field
		kind          kind
		opens, answer string
		bad           Text
		badAnswer     string
		got           func() bool
	}{
		{Input("s", &s), kindText, "text", " kept as it is ", -1, "", func() bool { return s == " kept as it is " }},
		{Input("m", &m, "GET", "POST"), kindList, "PATCH", "POST", -1, "", func() bool { return m == "POST" }},
		{Input("n", &n), kindNumber, "42", " -3 ", TextNotWhole, "3.5", func() bool { return n == -3 }},
		{Input("small", &small), kindNumber, "1", "127", TextOutOfRange, "128", func() bool { return small == 127 }},
		{Input("u", &u), kindNumber, "7", "8", TextOutOfRange, "-8", func() bool { return u == 8 }},
		{Input("unsigned", &unsigned), kindNumber, "0", "9", TextNotWhole, "", func() bool { return unsigned == 9 }},
		{Input("x", &x), kindNumber, "1.5", "2.25", TextNotNumber, "two", func() bool { return x == 2.25 }},
		{Input("d", &d), kindNumber, "1m30s", "2h", TextNotTime, "2", func() bool { return d == 2*time.Hour }},
		{Input("b", &b), kindCheck, "true", "false", -1, "", func() bool { return !b }},
		{Memo("notes", &notes, 5), kindMemo, "one\ntwo", "three\n", -1, "", func() bool { return notes == "three\n" }},
		{Folder("none", &none), kindFolder, "", `C:\x`, -1, "", func() bool { return none == `C:\x` }},
	} {
		if c.f.kind != c.kind || c.f.value != c.opens {
			t.Errorf("%s: kind %d with %q, want %d with %q", c.f.label, c.f.kind, c.f.value, c.kind, c.opens)
		}
		if c.bad >= 0 {
			if _, err := c.f.parse(c.badAnswer); err == nil || err.Error() != textOf(c.bad) {
				t.Errorf("%s: %q gives %v, want %q", c.f.label, c.badAnswer, err, textOf(c.bad))
			}
		}
		store, err := c.f.parse(c.answer)
		if err != nil {
			t.Errorf("%s: %q gives %v", c.f.label, c.answer, err)
			continue
		}
		if c.got() {
			t.Errorf("%s: written before its time", c.f.label)
		}
		if store(); !c.got() {
			t.Errorf("%s: %q was not written", c.f.label, c.answer)
		}
	}

	if few, many := Memo("x", &s, 0).lines, Memo("x", &s, 8).lines; few != 3 || many != 8 {
		t.Errorf("a memo of 0 lines shows %d, and one of 8, %d", few, many)
	}

	if v := View("x", "a\nb", 1); v.parse != nil || v.value != "a\nb" || v.lines != 3 {
		t.Errorf("a view that asks, or shows something else: %+v", v)
	}

	if one := Input("x", &s); one.wrap || !one.Wrap().wrap || one.wrap {
		t.Error("Wrap does not return a field apart")
	}

	m = "PATCH"
	if o := Input("m", &m, "GET", "POST").options; !slices.Equal(o, []string{"PATCH", "GET", "POST"}) {
		t.Errorf("the value in use is not offered: %q", o)
	}
}

// A mistake in the program is told at once, not when somebody opens the
// form.
func TestMistakesPanic(t *testing.T) {
	var (
		s string
		b bool
		n int
	)
	for name, f := range map[string]func(){
		"not a pointer":    func() { Input("x", s) },
		"nil":              func() { Input("x", (*int)(nil)) },
		"a slice":          func() { Input("x", &[]string{}) },
		"a bool to choose": func() { Input("x", &b, "yes", "no") },
		"a bad choice":     func() { Input("x", &n, "1", "two") },
		"a nil memo":       func() { Memo("x", nil, 5) },
		"a nil path":       func() { File("x", nil) },
		"two cancels":      func() { Buttons("OK", "Cancel", "No") },
	} {
		func() {
			defer func() {
				if recover() == nil {
					t.Errorf("%s: no panic", name)
				}
			}()
			f()
		}()
	}
}

// What the buttons say is not a line of the form: the lines keep their
// numbers wherever it goes.
func TestButtons(t *testing.T) {
	SetText(TextOK, "Vale")
	SetText(TextCancel, "Cancelar")
	t.Cleanup(func() {
		SetText(TextOK, "OK")
		SetText(TextCancel, "Cancel")
	})
	s := ""
	for _, c := range []struct {
		name   string
		fields []Field
		want   buttons
	}{
		{"none", nil, buttons{ok: "Vale", cancel: "Cancelar"}},
		{"one", []Field{Buttons("Close")}, buttons{ok: "Close", one: true}},
		{"one of SetText", []Field{Buttons("")}, buttons{ok: "Vale", one: true}},
		{"two", []Field{Buttons("Save", "Discard")}, buttons{ok: "Save", cancel: "Discard"}},
		{"two of SetText", []Field{Buttons("", "")}, buttons{ok: "Vale", cancel: "Cancelar"}},
		{"the last counts", []Field{Buttons("Close"), Buttons("Save", "")}, buttons{ok: "Save", cancel: "Cancelar"}},
		{"wrapped", []Field{Buttons("Close").Wrap()}, buttons{ok: "Close", one: true}},
	} {
		fields := append([]Field{Note("first"), Input("second", &s)}, c.fields...)
		fields = append(fields, Input("third", &s))
		lines, b := split(fields)
		if b != c.want {
			t.Errorf("%s: %+v, want %+v", c.name, b, c.want)
		}
		var labels []string
		for _, d := range lines {
			labels = append(labels, d.label)
		}
		if !slices.Equal(labels, []string{"first", "second", "third"}) {
			t.Errorf("%s: the lines are %q", c.name, labels)
		}
	}
}

func TestNoWindowIsACancel(t *testing.T) {
	s := "same"
	f := Form(nil, "x", Input("s", &s))
	f.Select()
	f.Close()
	if f.Wait() || s != "same" {
		t.Error("a form with no window was accepted")
	}
	if Form(nil, "x", Note("one"), Buttons("Close")).Wait() {
		t.Error("a form of one button with no window was accepted")
	}
	if p, ok := PickFile(nil, "x").Wait(); ok || p != "" {
		t.Error("a picker with no window gave a path")
	}
}
