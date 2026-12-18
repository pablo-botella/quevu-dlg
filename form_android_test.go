//go:build cgo && !quevu_nogui

package dlg

import (
	"errors"
	"io/fs"
	"math"
	"os"
	"strings"
	"testing"
	"time"

	ui "github.com/pablo-botella/quevu-dlg/internal/droidtest"
	"github.com/pablo-botella/quevu/qui"
)

// These tests run in a phone, or in its emulator: quevu-apk -test makes an
// application of them. They open a real window and do in it what a user
// would do; the keys go through the system, as those of a keyboard.

func TestMain(m *testing.M) {
	code := m.Run()
	// What was said last is still on its way to the log.
	time.Sleep(500 * time.Millisecond)
	os.Exit(code)
}

func until(t *testing.T, what string, ok func() bool) {
	t.Helper()
	for i := 0; !ok(); i++ {
		if i > 1000 {
			t.Fatalf("never happened: %s", what)
		}
		time.Sleep(10 * time.Millisecond)
	}
}

func answer[T any](t *testing.T, what string, c <-chan T) (v T) {
	t.Helper()
	select {
	case v = <-c:
	case <-time.After(10 * time.Second):
		t.Fatalf("no answer: %s", what)
	}
	return v
}

func TestForms(t *testing.T) {
	w := qui.NewWindow("quevu-dlg test")
	w.SetStats(0, nil)
	w.OpenControls("Table").Add("Row").Set(qui.State{Color: qui.Green, Text: "fine"})
	ui.Use(w.Call)

	// Opened before the window: the form waits for it, a picker does not.
	if _, ok := PickFile(w, "Early").Wait(); ok {
		t.Fatal("a picker before the window gave a path")
	}
	name := "before"
	early := Form(w, "Early", Input("Name", &name))
	ready, ran := make(chan bool, 1), make(chan error, 1)
	w.OnReady(func() { ready <- true })
	go func() { ran <- w.Run() }()
	select {
	case <-ready:
	case err := <-ran:
		t.Fatal(err)
	case <-time.After(20 * time.Second):
		t.Fatal("the window does not open")
	}

	// tab presses Tab and waits for the keyboard on the next control.
	tab := func(t *testing.T, next int) {
		t.Helper()
		ui.Key(ui.Tab)
		for i := 0; ui.Focused() != next; i++ {
			if i > 300 {
				t.Fatalf("Tab went to %d, not to %d", ui.Focused(), next)
			}
			time.Sleep(10 * time.Millisecond)
		}
	}
	front := func(t *testing.T, n int) {
		t.Helper()
		until(t, "a form with the keyboard", func() bool { return ui.Controls() == n && ui.Focused() == 0 })
	}
	gone := func(t *testing.T) {
		t.Helper()
		until(t, "the tab gone", func() bool { return ui.Forms() == 0 })
	}

	t.Run("a form opened before Run", func(t *testing.T) {
		front(t, 3)
		select {
		case <-early.Done():
			t.Fatal("over before anybody answered")
		default:
		}
		ui.SetText(0, "after")
		ui.Key(ui.Enter)
		answer(t, "OK", early.Done())
		if !early.Wait() || name != "after" {
			t.Fatalf("not accepted, or the name is %q", name)
		}
		gone(t)
	})

	const db = "/data/local/tmp/año & cía.db"
	url, method, retries, cache, path, out := "http://a", "GET", 3, true, db, "/data/local/tmp"
	open := func() *FormTab {
		return Form(w, "Connection",
			Note("A note that is long enough to need more than one line when the window is narrow, and one when it is wide."),
			Input("Url", &url),
			Input("Method", &method, "GET", "POST"),
			Input("Retries", &retries),
			Input("Cache & _carry", &cache),
			Password("Password", new("secret")),
			File("Database", &path, "*.db", "*.sqlite"),
			Folder("Output", &out),
		)
	}
	// A file has a button to browse and a folder has none, and Cancel goes
	// before OK.
	const (
		cURL = iota
		cMethod
		cRetries
		cCache
		cPassword
		cPath
		cBrowse
		cOut
		cCancel
		cOK
		controls
	)

	t.Run("OK writes the variables", func(t *testing.T) {
		f := open()
		front(t, controls)
		kinds := []string{"text", "list", "number", "check", "password", "text", "button", "text", "button", "button"}
		for i, k := range kinds {
			if got := ui.Kind(i); got != k {
				t.Errorf("control %d is a %s, not a %s", i, got, k)
			}
		}
		readable(t, "with the colors of the system")
		if ui.Text(cURL) != "http://a" || ui.Text(cPath) != db || ui.Text(cMethod) != "GET" {
			t.Fatalf("opened with %q, %q and %q", ui.Text(cURL), ui.Text(cPath), ui.Text(cMethod))
		}
		if ui.Text(cCache) != "Cache & _carry" || !ui.Checked(cCache) {
			t.Fatalf("the check box says %q, ticked %v", ui.Text(cCache), ui.Checked(cCache))
		}
		for i := cURL; i < cOK; i++ {
			tab(t, i+1)
		}
		ui.SetText(cURL, "http://ñ")
		ui.SetText(cMethod, "POST")
		ui.SetText(cRetries, "1.5")
		ui.Click(cCache)
		ui.Click(cOK)
		until(t, "the complaint", func() bool { return strings.HasPrefix(ui.Message(), "Retries: ") })
		until(t, "the keyboard on the bad field", func() bool { return ui.Focused() == cRetries })
		if url != "http://a" || !cache {
			t.Fatal("variables written though the form was not accepted")
		}
		ui.SetText(cRetries, "5")
		ui.Key(ui.Enter)
		answer(t, "OK", f.Done())
		if !f.Wait() || url != "http://ñ" || method != "POST" || retries != 5 || cache || path != db {
			t.Fatalf("got %q %q %d %v %q", url, method, retries, cache, path)
		}
		gone(t)
	})

	t.Run("Cancel touches nothing", func(t *testing.T) {
		for what, leave := range map[string]func(){
			"Back":           func() { ui.Key(ui.Back) },
			"Escape":         func() { ui.Key(ui.Escape) },
			"the button":     func() { ui.Click(cCancel) },
			"twice, then OK": func() { ui.Click(cCancel); ui.Click(cCancel); ui.Click(cOK) },
		} {
			f := open()
			front(t, controls)
			ui.SetText(cURL, "lost")
			leave()
			answer(t, what, f.Done())
			if f.Wait() || url != "http://ñ" {
				t.Fatalf("%s: accepted, or the variable changed: %q", what, url)
			}
			gone(t)
		}
	})

	t.Run("Select and Close", func(t *testing.T) {
		one := open()
		front(t, controls)
		ui.Key(ui.Tab)
		ui.Key(ui.Tab)
		until(t, "the third control", func() bool { return ui.Focused() == cRetries })
		two := Form(w, "Two", Input("Name", &name))
		front(t, 3)
		if ui.Forms() != 2 {
			t.Fatalf("%d forms", ui.Forms())
		}
		one.Select()
		until(t, "the first back, where it was", func() bool { return ui.Controls() == controls && ui.Focused() == cRetries })
		one.Close()
		two.Close()
		answer(t, "one", one.Done())
		answer(t, "two", two.Done())
		if one.Wait() || two.Wait() {
			t.Fatal("closed is not canceled")
		}
		gone(t)
	})

	t.Run("a field of files is written by hand", func(t *testing.T) {
		f := open()
		front(t, controls)
		ui.SetText(cPath, "/sdcard/Download/other.db")
		ui.SetText(cOut, "/sdcard/Download")
		ui.Click(cOK)
		answer(t, "OK", f.Done())
		if !f.Wait() || path != "/sdcard/Download/other.db" || out != "/sdcard/Download" {
			t.Fatalf("got %q and %q", path, out)
		}
		path = db
		gone(t)
	})

	t.Run("turned, the form keeps what was written and what has the keyboard in sight", func(t *testing.T) {
		f := open()
		front(t, controls)
		t.Cleanup(func() {
			ui.Turn(false)
			f.Close()
		})
		ui.SetText(cURL, "written")
		ui.Turn(true)
		until(t, "the screen sideways", ui.Sideways)
		// Meanwhile the window loses the keyboard for a moment.
		time.Sleep(time.Second)
		until(t, "a form that does not fit", func() bool { return !ui.InSight(cOK) })
		if got := ui.Text(cURL); got != "written" {
			t.Fatalf("turned, the field has %q", got)
		}
		ui.Focus(cURL)
		for i := cURL; i < cCancel; i++ {
			tab(t, i+1)
			until(t, "the control in sight", func() bool { return ui.InSight(i + 1) })
		}
		ui.Turn(false)
		until(t, "the screen as it was", func() bool { return !ui.Sideways() })
		time.Sleep(time.Second)
		until(t, "Cancel still with the keyboard", func() bool { return ui.Focused() == cCancel })
		if got := ui.Text(cURL); got != "written" {
			t.Fatalf("turned back, the field has %q", got)
		}
		ui.Key(ui.Enter)
		answer(t, "Enter on Cancel", f.Done())
		if f.Wait() || url != "http://ñ" {
			t.Fatal("Enter on Cancel was OK")
		}
		gone(t)
	})

	t.Run("new colors keep what was written and where the keyboard was", func(t *testing.T) {
		f := open()
		front(t, controls)
		ui.SetText(cURL, "kept")
		ui.Focus(cRetries)
		if !ui.Night(true) {
			f.Close()
			answer(t, "Close", f.Done())
			gone(t)
			t.Skip("before Android 12 a program cannot have colors of its own")
		}
		until(t, "dark colors", ui.Dark)
		until(t, "the form again, with its keyboard", func() bool {
			return ui.Controls() == controls && ui.Focused() == cRetries
		})
		if got := ui.Text(cURL); got != "kept" {
			t.Errorf("dark, the field has %q", got)
		}
		readable(t, "dark")
		ui.Night(false)
		until(t, "the colors of the system", func() bool { return !ui.Dark() })
		until(t, "the form again", func() bool { return ui.Controls() == controls && ui.Text(cURL) == "kept" })
		ui.Key(ui.Escape)
		answer(t, "Escape", f.Done())
		gone(t)
	})

	t.Run("a memo and a view", func(t *testing.T) {
		long := strings.Repeat("a line of a log\n", 80) + "last"
		notes := "one\r\ntwo"
		f := Form(w, "Memo", Memo("Notes", &notes, 5), View("Log", long, 5), Input("Name", &name))
		front(t, 5)
		if ui.Kind(0) != "memo" || ui.Kind(1) != "view" {
			t.Fatalf("a %s and a %s", ui.Kind(0), ui.Kind(1))
		}
		if ui.Text(0) != "one\ntwo" || ui.Text(1) != long {
			t.Fatalf("opened with %q", ui.Text(0))
		}
		if ui.Height(0) < 2*ui.Height(2) || ui.Height(1) < 2*ui.Height(2) {
			t.Errorf("five lines are %d and %d high, and one %d", ui.Height(0), ui.Height(1), ui.Height(2))
		}
		// Enter is for the memo and Tab for the form.
		ui.Key(ui.Enter)
		until(t, "the line started", func() bool { return strings.Count(ui.Text(0), "\n") == 2 })
		ui.Key(ui.Tab)
		until(t, "Tab to the view", func() bool { return ui.Focused() == 1 })
		// With nothing to write in, Enter is OK.
		ui.Key(ui.Enter)
		answer(t, "Enter on a view", f.Done())
		if !f.Wait() || strings.Count(notes, "\n") != 2 || strings.Contains(notes, "\r") {
			t.Fatalf("got %q", notes)
		}
		gone(t)
	})

	t.Run("long labels do not widen the form", func(t *testing.T) {
		long := strings.TrimSpace(strings.Repeat("a label that goes on ", 8))
		check := false
		f := Form(w, "Labels", Input(long, &name), Input(long, &name).Wrap(), Input(long, &check), Input(long, &check).Wrap())
		front(t, 6)
		until(t, "one line cut, or the lines it needs", func() bool {
			return ui.Lines(0) == 1 && ui.Cut(0) && ui.Lines(1) > 1 && !ui.Cut(1) &&
				ui.Lines(2) == 1 && ui.Cut(2) && ui.Lines(3) > 1 && !ui.Cut(3)
		})
		for i := 0; i < 4; i++ {
			if ui.Width(i) > ui.Width(-1) {
				t.Errorf("control %d is %d wide, in a form of %d", i, ui.Width(i), ui.Width(-1))
			}
		}
		f.Close()
		answer(t, "Close", f.Done())
		gone(t)
	})

	t.Run("a folder is not picked", func(t *testing.T) {
		// What Android gives for a folder is not a file to open: the
		// picker answers at once, as a user who cancels.
		got := make(chan bool, 1)
		go func() { _, ok := PickFolder(w, "Where").Wait(); got <- ok }()
		if answer(t, "the folder", got) {
			t.Error("the picker of folders gave something")
		}
	})

	t.Run("one button, and words of its own", func(t *testing.T) {
		// With nothing to fill in, a button may not take the keyboard: it
		// does not while the user touches the screen.
		shown := func(t *testing.T, n int) {
			t.Helper()
			until(t, "a form with nothing to fill in", func() bool { return ui.Controls() == n })
		}
		// The one button is OK, whichever way it is pressed.
		for what, leave := range map[string]func(){
			"Back":       func() { ui.Key(ui.Back) },
			"Enter":      func() { ui.Key(ui.Enter) },
			"Escape":     func() { ui.Key(ui.Escape) },
			"the button": func() { ui.Click(0) },
		} {
			f := Form(w, "About", Note("Version 1.2"), Buttons("Close"))
			shown(t, 1)
			if ui.Kind(0) != "button" || ui.Text(0) != "Close" {
				t.Fatalf("%s: a %s that says %q", what, ui.Kind(0), ui.Text(0))
			}
			leave()
			answer(t, what, f.Done())
			if !f.Wait() {
				t.Fatalf("%s: the one button was not OK", what)
			}
			gone(t)
		}

		// With something to fill in, Escape accepts it too.
		who := "nobody"
		f := Form(w, "Who", Input("Name", &who), Buttons(""))
		front(t, 2)
		if got := ui.Text(1); got != "OK" {
			t.Fatalf("the button says %q", got)
		}
		ui.SetText(0, "somebody")
		ui.Key(ui.Escape)
		answer(t, "Escape", f.Done())
		if !f.Wait() || who != "somebody" {
			t.Fatalf("Escape on the one button: %v, %q", f.Wait(), who)
		}
		gone(t)

		// Each form has its words: two at once do not mix them. Cancel
		// goes before OK.
		one := Form(w, "One", Input("Name", &who), Buttons("Save", "Discard"))
		front(t, 3)
		two := Form(w, "Two", Note("Two"), Buttons("Go on"))
		shown(t, 1)
		if got := ui.Text(0); got != "Go on" {
			t.Errorf("the second says %q", got)
		}
		one.Select()
		front(t, 3)
		if ui.Text(1) != "Discard" || ui.Text(2) != "Save" {
			t.Errorf("the first says %q and %q", ui.Text(1), ui.Text(2))
		}
		ui.SetText(0, "lost")
		ui.Key(ui.Back)
		answer(t, "Back", one.Done())
		if one.Wait() || who != "somebody" {
			t.Fatalf("Back with a Cancel: %v, %q", one.Wait(), who)
		}
		two.Select()
		shown(t, 1)
		ui.Key(ui.Enter)
		answer(t, "Enter", two.Done())
		if !two.Wait() {
			t.Fatal("Enter on the one button was not OK")
		}
		gone(t)
	})

	t.Run("the end of the window is a cancel", func(t *testing.T) {
		f := open()
		front(t, controls)
		ui.SetText(cURL, "lost")
		// The picker of the system is another program, and nobody is here
		// to answer it: the end of the window closes it, and that is a
		// cancel for the field and for the picker that waited its turn.
		ui.Click(cBrowse)
		late := PickFile(w, "Left open", "*.db")
		time.Sleep(2 * time.Second)
		w.Quit()
		if err := answer(t, "Run", ran); err != nil {
			t.Fatal(err)
		}
		answer(t, "the form", f.Done())
		if f.Wait() || url != "http://ñ" {
			t.Fatal("the form was accepted")
		}
		if name, ok := late.Wait(); ok {
			t.Fatalf("a picker nobody answered gave %q", name)
		}
		if path != db {
			t.Fatalf("a picker nobody answered wrote %q", path)
		}
		if Form(w, "Late", Input("Url", &url)).Wait() {
			t.Fatal("a form after the window was accepted")
		}
		if _, ok := PickFile(w, "Late").Wait(); ok {
			t.Fatal("a picker after the window gave a path")
		}
	})
}

// readable says whether the complaints of the form in sight can be read
// on it: 4.5 to 1 at least, the contrast that letters of their size need.
func readable(t *testing.T, when string) {
	t.Helper()
	line, back := ui.Colors()
	if c := contrast(line, back); c < 4.5 {
		t.Errorf("%s, the complaints are %06x on %06x: a contrast of %.1f to 1", when, line, back, c)
	}
}

// contrast is the one between two colors, as WCAG 2 counts it.
func contrast(a, b uint32) float64 {
	light := func(c uint32) float64 {
		part := func(v uint32) float64 {
			x := float64(v&0xff) / 255
			if x <= 0.04045 {
				return x / 12.92
			}
			return math.Pow((x+0.055)/1.055, 2.4)
		}
		return 0.2126*part(c>>16) + 0.7152*part(c>>8) + 0.0722*part(c) + 0.05
	}
	return math.Max(light(a), light(b)) / math.Min(light(a), light(b))
}

// A name of the system is asked of the system, with a window or without:
// one that nobody has is an error, and so is one to write.
func TestANameNobodyHas(t *testing.T) {
	const name = "content://com.example.nobody.documents/document/1"
	for what, open := range map[string]func(string) (*os.File, error){"Open": Open, "Create": Create} {
		f, err := open(name)
		if err == nil {
			f.Close()
			t.Fatalf("%s opened it", what)
		}
		var at *fs.PathError
		if !errors.As(err, &at) || at.Path != name {
			t.Fatalf("%s: %v", what, err)
		}
		t.Logf("%s: %v", what, err)
	}
}
