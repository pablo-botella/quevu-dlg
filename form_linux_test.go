//go:build cgo && !android && !quevu_nogui

package dlg

import (
	"errors"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
	"time"

	ui "github.com/pablo-botella/quevu-dlg/internal/gtktest"
	"github.com/pablo-botella/quevu/qui"
)

// The test opens a real window and does in it what a user would do. It is
// meant for a virtual display, with a window manager:
//
//	xvfb-run -a dbus-run-session -- sh -c 'xfwm4 & sleep 2; go test .'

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

	// Opened before the window: the form waits for it, a picker does not.
	if _, ok := PickFile(w, "Early").Wait(); ok {
		t.Fatal("a picker before the window gave a path")
	}
	name := "before"
	early := Form(w, "Early", Input("Name", &name))
	ready, ran := make(chan bool, 1), make(chan error, 1)
	w.OnReady(func() { ready <- true })
	go func() {
		runtime.LockOSThread()
		ran <- w.Run()
	}()
	select {
	case <-ready:
	case err := <-ran:
		if errors.Is(err, qui.ErrNoWindow) {
			t.Skip(err)
		}
		t.Fatal(err)
	case <-time.After(20 * time.Second):
		t.Fatal("the window does not open")
	}

	front := func(n int) {
		t.Helper()
		until(t, "a form with the keyboard", func() bool { return ui.Controls() == n && ui.Focused() == 0 })
	}
	gone := func() {
		t.Helper()
		until(t, "the tab gone", func() bool { return ui.Controls() == 0 })
	}
	dir := t.TempDir()
	db := filepath.Join(dir, "año & cía.db")
	if err := os.WriteFile(db, nil, 0o644); err != nil {
		t.Fatal(err)
	}

	t.Run("a form opened before Run", func(t *testing.T) {
		front(3)
		select {
		case <-early.Done():
			t.Fatal("over before anybody answered")
		default:
		}
		ui.SetText(0, "after")
		ui.Key(ui.Return)
		answer(t, "OK", early.Done())
		if !early.Wait() || name != "after" {
			t.Fatalf("not accepted, or the name is %q", name)
		}
		gone()
	})

	url, method, retries, cache, path, out := "http://a", "GET", 3, true, db, dir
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
	const (
		cURL = iota
		cMethod
		cRetries
		cCache
		cPassword
		cPath
		cPathBrowse
		cOut
		cOutBrowse
		cOK
		cCancel
		controls
	)

	t.Run("OK writes the variables", func(t *testing.T) {
		f := open()
		front(controls)
		if ui.Text(cURL) != "http://a" || ui.Text(cPath) != db || ui.Text(cMethod) != "GET" {
			t.Fatalf("opened with %q, %q and %q", ui.Text(cURL), ui.Text(cPath), ui.Text(cMethod))
		}
		for i := cURL; i < cCancel; i++ {
			ui.Key(ui.Tab)
			until(t, "Tab to the next control", func() bool { return ui.Focused() == i+1 })
		}
		ui.SetText(cURL, "http://ñ")
		ui.SetText(cMethod, "POST")
		ui.SetText(cRetries, "many")
		ui.Click(cCache)
		ui.Click(cOK)
		until(t, "the complaint", func() bool { return strings.HasPrefix(ui.Message(), "Retries: ") })
		until(t, "the keyboard on the bad field", func() bool { return ui.Focused() == cRetries })
		if url != "http://a" || !cache {
			t.Fatal("variables written though the form was not accepted")
		}
		ui.SetText(cRetries, "5")
		ui.Key(ui.Return)
		answer(t, "OK", f.Done())
		if !f.Wait() || url != "http://ñ" || method != "POST" || retries != 5 || cache || path != db || out != dir {
			t.Fatalf("got %q %q %d %v %q %q", url, method, retries, cache, path, out)
		}
		gone()
	})

	t.Run("Cancel touches nothing", func(t *testing.T) {
		for what, leave := range map[string]func(){
			"Escape":         func() { ui.Key(ui.Escape) },
			"the button":     func() { ui.Click(cCancel) },
			"twice, then OK": func() { ui.Click(cCancel); ui.Click(cCancel); ui.Click(cOK) },
		} {
			f := open()
			front(controls)
			ui.SetText(cURL, "lost")
			leave()
			answer(t, what, f.Done())
			if f.Wait() || url != "http://ñ" {
				t.Fatalf("%s: accepted, or the variable changed: %q", what, url)
			}
			gone()
		}
	})

	t.Run("Select and Close", func(t *testing.T) {
		one := open()
		front(controls)
		ui.Key(ui.Tab)
		ui.Key(ui.Tab)
		until(t, "the third control", func() bool { return ui.Focused() == cRetries })
		two := Form(w, "Two", Input("Name", &name))
		front(3)
		one.Select()
		until(t, "the first back, where it was", func() bool { return ui.Controls() == controls && ui.Focused() == cRetries })
		one.Close()
		two.Close()
		answer(t, "one", one.Done())
		answer(t, "two", two.Done())
		if one.Wait() || two.Wait() {
			t.Fatal("closed is not canceled")
		}
		gone()
	})

	waitPicker := func(title string) {
		t.Helper()
		until(t, "the picker "+title, func() bool { return ui.Picker(title) })
	}

	t.Run("the picker of a field", func(t *testing.T) {
		path = filepath.Join(dir, "not there", "either.db")
		f := open()
		front(controls)
		ui.Click(cPathBrowse)
		ui.Click(cPathBrowse)
		waitPicker("Database")
		ui.Cancel()
		until(t, "the picker gone", func() bool { return !ui.Picker("Database") })
		time.Sleep(200 * time.Millisecond)
		if ui.Picker("Database") {
			t.Fatal("two clicks, two pickers")
		}
		if got := ui.Text(cPath); got != path {
			t.Fatalf("canceled, the field has %q", got)
		}

		ui.SetText(cPath, db)
		ui.Click(cPathBrowse)
		waitPicker("Database")
		until(t, "the file of the field chosen", func() bool { return ui.PickerFile() == db })
		ui.SetText(cPath, "")
		ui.Accept()
		until(t, "the path in the field", func() bool { return ui.Text(cPath) == db })

		ui.Click(cOutBrowse)
		waitPicker("Output")
		until(t, "the folder of the field chosen", func() bool { return ui.PickerFile() == dir })
		ui.SetText(cOut, "")
		ui.Accept()
		until(t, "the folder in the field", func() bool { return ui.Text(cOut) == dir })
		ui.Click(cOK)
		answer(t, "OK", f.Done())
		if !f.Wait() || path != db {
			t.Fatalf("got %q", path)
		}
		gone()
	})

	t.Run("closed under a picker", func(t *testing.T) {
		f := open()
		front(controls)
		ui.Click(cPathBrowse)
		waitPicker("Database")
		f.Close()
		time.Sleep(200 * time.Millisecond)
		if !ui.Picker("Database") {
			t.Fatal("the picker went with the tab")
		}
		ui.Cancel()
		answer(t, "Close", f.Done())
		gone()
	})

	t.Run("a form in a small window scrolls to what has the keyboard", func(t *testing.T) {
		ui.Resize(520, 260)
		f := open()
		front(controls)
		until(t, "a form that does not fit", func() bool { return !ui.InSight(cCancel) })
		for i := cURL; i < cCancel; i++ {
			ui.Key(ui.Tab)
			until(t, "Tab to the next control", func() bool { return ui.Focused() == i+1 })
			until(t, "the control in sight", func() bool { return ui.InSight(i + 1) })
		}
		ui.Key(ui.Return)
		answer(t, "Enter on Cancel", f.Done())
		if f.Wait() {
			t.Fatal("Enter on Cancel was OK")
		}
		gone()
		ui.Resize(1000, 600)
	})

	t.Run("a memo and a view", func(t *testing.T) {
		long := strings.Repeat("a line of a log\n", 80) + "last"
		notes := "one\r\ntwo"
		f := Form(w, "Memo", Memo("Notes", &notes, 5), View("Log", long, 5), Input("Name", &name))
		front(5)
		if ui.Text(0) != "one\ntwo" || ui.Text(1) != long {
			t.Fatalf("opened with %q", ui.Text(0))
		}
		if d := ui.Height(0) - ui.Height(1); d < -2 || d > 2 {
			t.Errorf("the height is not shared: %d and %d", ui.Height(0), ui.Height(1))
		}
		width, height := ui.Width(0), ui.Height(0)
		ui.Resize(1100, 700)
		until(t, "the memo grown", func() bool { return ui.Width(0) == width+100 && ui.Height(0) >= height+45 })
		ui.Resize(600, 220)
		until(t, "the memo at its fewest lines", func() bool { return ui.Height(0) < height })

		// The wheel is for the form when the memo has nothing to move.
		ui.Wheel(1, 1)
		if ui.Scrolled() != 0 {
			t.Error("the wheel over a long text moved the form")
		}
		ui.Wheel(0, 1)
		if ui.Scrolled() == 0 {
			t.Error("the wheel over a short text did not move the form")
		}
		ui.Resize(1000, 600)

		// Enter is for the memo and Tab for the form.
		ui.Key(ui.Return)
		until(t, "the line started", func() bool { return ui.Text(0) == "\none\ntwo" })
		ui.Key(ui.Tab)
		until(t, "Tab to the view", func() bool { return ui.Focused() == 1 })
		// With nothing to write in, Enter is OK.
		ui.Key(ui.Return)
		answer(t, "Enter on a view", f.Done())
		if !f.Wait() || notes != "\none\ntwo" {
			t.Fatalf("got %q", notes)
		}
		gone()
	})

	t.Run("long labels do not widen the form", func(t *testing.T) {
		long := strings.TrimSpace(strings.Repeat("a label that goes on ", 8))
		check := false
		ui.Resize(560, 500)
		f := Form(w, "Labels", Input(long, &name), Input(long, &name).Wrap(), Input(long, &check), Input(long, &check).Wrap())
		front(6)
		if a, b := ui.Height(0), ui.Height(1); a != b {
			t.Errorf("the field grew with its label: %d, not %d", b, a)
		}
		if a, b := ui.Height(2), ui.Height(3); a >= b {
			t.Errorf("a check box on one line is %d high, and folded %d", a, b)
		}
		until(t, "the check boxes inside the window", func() bool { return ui.Width(2) < 560-260 && ui.Width(3) < 560-260 })
		f.Close()
		answer(t, "Close", f.Done())
		gone()
		ui.Resize(1000, 600)
	})

	t.Run("the window comes back for a form", func(t *testing.T) {
		ui.Minimize()
		until(t, "the window away", ui.Minimized)
		f := open()
		until(t, "the window back", func() bool { return !ui.Minimized() })
		front(controls)
		ui.Click(cCancel)
		answer(t, "Cancel", f.Done())
		gone()

		// A picker does not bring it back: it stands by itself.
		ui.Minimize()
		until(t, "the window away", ui.Minimized)
		p := PickFile(w, "Alone")
		waitPicker("Alone")
		if !ui.Minimized() {
			t.Error("the window came back for a picker")
		}
		ui.Cancel()
		answer(t, "Cancel", p.Done())
		f = open()
		until(t, "the window back", func() bool { return !ui.Minimized() })
		f.Close()
		gone()
	})

	t.Run("pickers by themselves", func(t *testing.T) {
		type result struct {
			path string
			ok   bool
		}
		got := make(chan result, 1)
		run := func(p *Picker[string]) {
			go func() {
				s, ok := p.Wait()
				got <- result{s, ok}
			}()
		}
		for title, p := range map[string]func(string) *Picker[string]{
			"One":   func(s string) *Picker[string] { return PickFile(w, s, "*.db") },
			"Write": func(s string) *Picker[string] { return PickSave(w, s, "*.csv") },
			"Where": func(s string) *Picker[string] { return PickFolder(w, s) },
		} {
			run(p(title))
			waitPicker(title)
			ui.Cancel()
			if r := answer(t, title, got); r.ok {
				t.Errorf("%s: canceled, it gave %q", title, r.path)
			}
		}

		run(PickFile(w, "Pick one", "*.db"))
		waitPicker("Pick one")
		ui.Pick(db)
		until(t, "the file chosen", func() bool { return ui.PickerFile() == db })
		ui.Accept()
		if r := answer(t, "one file", got); r.path != db {
			t.Errorf("one file: %q", r.path)
		}

		// A name with no extension gets one, and what is already there is
		// asked about.
		t.Chdir(dir) // where a picker with nothing to start from starts
		save := func(name string) {
			t.Helper()
			run(PickSave(w, "Save it", "*.csv"))
			waitPicker("Save it")
			ui.Pick(name)
			until(t, "the name written", func() bool { return filepath.Base(ui.PickerFile()) == name })
			time.Sleep(300 * time.Millisecond) // the list of files is being read
			ui.Accept()
		}
		report := filepath.Join(dir, "report.csv")
		save("report")
		if r := answer(t, "a file to write", got); r.path != report {
			t.Errorf("a file to write: %q, want %q", r.path, report)
		}
		os.WriteFile(report, nil, 0o644)
		save("report")
		until(t, "the whole name in the picker again", func() bool { return ui.PickerFile() == report })
		select {
		case r := <-got:
			t.Errorf("%q would be replaced and nobody asked", r.path)
		default:
			ui.Cancel()
			answer(t, "Cancel", got)
		}
	})

	t.Run("one button, and words of its own", func(t *testing.T) {
		// The one button is OK, whichever way it is pressed.
		for what, leave := range map[string]func(){
			"Enter":      func() { ui.Key(ui.Return) },
			"Escape":     func() { ui.Key(ui.Escape) },
			"the button": func() { ui.Click(0) },
		} {
			f := Form(w, "About", Note("Version 1.2"), Buttons("Close"))
			front(1)
			if got := ui.Text(0); got != "Close" {
				t.Fatalf("%s: the button says %q", what, got)
			}
			leave()
			answer(t, what, f.Done())
			if !f.Wait() {
				t.Fatalf("%s: the one button was not OK", what)
			}
			gone()
		}

		// With something to fill in, Escape accepts it too.
		who := "nobody"
		f := Form(w, "Who", Input("Name", &who), Buttons(""))
		front(2)
		if got := ui.Text(1); got != "OK" {
			t.Fatalf("the button says %q", got)
		}
		ui.SetText(0, "somebody")
		ui.Key(ui.Escape)
		answer(t, "Escape", f.Done())
		if !f.Wait() || who != "somebody" {
			t.Fatalf("Escape on the one button: %v, %q", f.Wait(), who)
		}
		gone()

		// Each form has its words: two at once do not mix them.
		one := Form(w, "One", Input("Name", &who), Buttons("Save", "Discard"))
		front(3)
		two := Form(w, "Two", Note("Two"), Buttons("Go on"))
		front(1)
		if got := ui.Text(0); got != "Go on" {
			t.Errorf("the second says %q", got)
		}
		one.Select()
		front(3)
		if ui.Text(1) != "Save" || ui.Text(2) != "Discard" {
			t.Errorf("the first says %q and %q", ui.Text(1), ui.Text(2))
		}
		ui.SetText(0, "lost")
		ui.Key(ui.Escape)
		answer(t, "Escape", one.Done())
		if one.Wait() || who != "somebody" {
			t.Fatalf("Escape with a Cancel: %v, %q", one.Wait(), who)
		}
		two.Select()
		front(1)
		ui.Key(ui.Return)
		answer(t, "Enter", two.Done())
		if !two.Wait() {
			t.Fatal("Enter on the one button was not OK")
		}
		gone()
	})

	t.Run("the end of the window is a cancel", func(t *testing.T) {
		f := open()
		front(controls)
		ui.SetText(cURL, "lost")
		ui.Click(cPathBrowse)
		waitPicker("Database")
		w.Quit()
		select {
		case <-ran:
			t.Fatal("the window went under a picker")
		case <-time.After(300 * time.Millisecond):
		}
		ui.Cancel()
		if err := answer(t, "Run", ran); err != nil {
			t.Fatal(err)
		}
		answer(t, "the form", f.Done())
		if f.Wait() || url != "http://ñ" {
			t.Fatal("the form was accepted")
		}
		if Form(w, "Late", Input("Url", &url)).Wait() {
			t.Fatal("a form after the window was accepted")
		}
		if _, ok := PickFile(w, "Late").Wait(); ok {
			t.Fatal("a picker after the window gave a path")
		}
	})
}
