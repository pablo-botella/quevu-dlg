//go:build cgo && !quevu_nogui

package dlg

import (
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
	"time"

	ui "github.com/pablo-botella/quevu-dlg/internal/cocoatest"
	"github.com/pablo-botella/quevu/qui"
)

// The window has to run on the first thread, and the only moment to ask
// for it is this one. The tests run on another.
func init() { runtime.LockOSThread() }

var mainThread = make(chan func())

func TestMain(m *testing.M) {
	code := make(chan int)
	go func() { code <- m.Run() }()
	for {
		select {
		case run := <-mainThread:
			run()
		case c := <-code:
			os.Exit(c)
		}
	}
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
	case <-time.After(20 * time.Second):
		t.Fatalf("no answer: %s", what)
	}
	return v
}

// picture leaves what is on the screen in the folder DLG_PICTURES, if any.
func picture(name string) {
	if dir := os.Getenv("DLG_PICTURES"); dir != "" {
		time.Sleep(500 * time.Millisecond)
		exec.Command("screencapture", "-x", filepath.Join(dir, name+".png")).Run()
	}
}

// The test opens a real window and does in it what a user would do.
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
	mainThread <- func() { ran <- w.Run() }
	select {
	case <-ready:
	case err := <-ran:
		t.Skipf("no window here: %v", err)
	case <-time.After(60 * time.Second):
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
	waitPicker := func(title string) {
		t.Helper()
		until(t, "the picker "+title, func() bool { return ui.Picker(title) })
	}
	dir := t.TempDir()
	db := filepath.Join(dir, "año & cía.db")
	if err := os.WriteFile(db, nil, 0o644); err != nil {
		t.Fatal(err)
	}

	t.Run("a form opened before Run", func(t *testing.T) {
		front(3)
		ui.SetText(0, "after")
		ui.Key(ui.Return)
		answer(t, "OK", early.Done())
		if !early.Wait() || name != "after" {
			t.Fatalf("not accepted, or the name is %q", name)
		}
		gone()
	})

	url, method, retries, cache, path, out, notes := "http://a", "GET", 3, true, db, dir, "one\r\ntwo"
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
			Memo("Notes", &notes, 4),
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
		cNotes
		cOK
		cCancel
		controls
	)

	t.Run("OK writes the variables", func(t *testing.T) {
		f := open()
		front(controls)
		picture("form")
		if ui.Text(cURL) != "http://a" || ui.Text(cPath) != db || ui.Text(cMethod) != "GET" || ui.Text(cNotes) != "one\ntwo" {
			t.Fatalf("opened with %q, %q, %q and %q", ui.Text(cURL), ui.Text(cPath), ui.Text(cMethod), ui.Text(cNotes))
		}
		ui.SetText(cURL, "http://ñ")
		ui.SetText(cMethod, "POST")
		ui.SetText(cRetries, "many")
		ui.Click(cCache)
		ui.Click(cOK)
		until(t, "the complaint", func() bool { return strings.HasPrefix(ui.Message(), "Retries: ") })
		until(t, "the keyboard on the bad field", func() bool { return ui.Focused() == cRetries })
		picture("complaint")
		if url != "http://a" || !cache {
			t.Fatal("variables written though the form was not accepted")
		}
		ui.SetText(cRetries, "5")
		ui.Key(ui.Return)
		answer(t, "OK", f.Done())
		if !f.Wait() || url != "http://ñ" || method != "POST" || retries != 5 || cache || path != db || out != dir || notes != "one\ntwo" {
			t.Fatalf("got %q %q %d %v %q %q %q", url, method, retries, cache, path, out, notes)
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

	t.Run("Tab, and Enter in a memo", func(t *testing.T) {
		a, b := "a", "b"
		text := "text"
		f := Form(w, "Keys", Input("A", &a), Memo("Text", &text, 4), Input("B", &b))
		front(5)
		ui.Key(ui.Tab)
		until(t, "Tab to the memo", func() bool { return ui.Focused() == 1 })
		ui.Key(ui.Return)
		until(t, "the line started", func() bool { return ui.Text(1) == "\ntext" })
		ui.Key(ui.Tab)
		until(t, "Tab out of the memo", func() bool { return ui.Focused() == 2 })
		ui.Key(ui.BackTab)
		until(t, "Shift+Tab back to the memo", func() bool { return ui.Focused() == 1 })
		ui.Key(ui.BackTab)
		until(t, "Shift+Tab to the first", func() bool { return ui.Focused() == 0 })
		ui.Key(ui.Return)
		answer(t, "OK", f.Done())
		if !f.Wait() || text != "\ntext" {
			t.Fatalf("got %q", text)
		}
		gone()
	})

	t.Run("Select and Close", func(t *testing.T) {
		one := open()
		front(controls)
		ui.SetText(cRetries, "x")
		ui.Click(cOK)
		until(t, "the keyboard on the bad field", func() bool { return ui.Focused() == cRetries })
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

	t.Run("a small window scrolls to what has the keyboard", func(t *testing.T) {
		ui.Resize(520, 280)
		f := open()
		front(controls)
		until(t, "a form that does not fit", func() bool { return !ui.InSight(cCancel) })
		ui.SetText(cRetries, "x")
		ui.Click(cOK)
		until(t, "the bad field in sight", func() bool { return ui.Focused() == cRetries && ui.InSight(cRetries) })
		f.Close()
		answer(t, "Close", f.Done())
		gone()
		ui.Resize(960, 600)
	})

	t.Run("the height is shared", func(t *testing.T) {
		long := strings.Repeat("a line of a log\n", 80) + "last"
		ui.Resize(700, 480)
		f := Form(w, "Memo", Memo("Notes", &notes, 5), View("Log", long, 5), Input("Name", &name))
		front(5)
		if ui.Text(1) != long {
			t.Error("the view has another text")
		}
		if d := ui.Height(0) - ui.Height(1); d < -2 || d > 2 {
			t.Errorf("the height is not shared: %d and %d", ui.Height(0), ui.Height(1))
		}
		width, height := ui.Width(0), ui.Height(0)
		ui.Resize(800, 580)
		until(t, "the memo grown", func() bool { return ui.Width(0) >= width+90 && ui.Height(0) >= height+45 })
		f.Close()
		answer(t, "Close", f.Done())
		gone()
		ui.Resize(960, 600)
	})

	t.Run("the picker of a field", func(t *testing.T) {
		f := open()
		front(controls)
		ui.Click(cPathBrowse)
		ui.Click(cPathBrowse)
		waitPicker("Database")
		picture("picker")
		ui.Cancel()
		until(t, "the picker gone", func() bool { return !ui.Picker("Database") })
		time.Sleep(300 * time.Millisecond)
		if ui.Picker("Database") {
			t.Fatal("two clicks, two pickers")
		}
		if got := ui.Text(cPath); got != db {
			t.Fatalf("canceled, the field has %q", got)
		}

		// Closed under a picker, the tab waits for it.
		ui.Click(cOutBrowse)
		waitPicker("Output")
		f.Close()
		time.Sleep(300 * time.Millisecond)
		if !ui.Picker("Output") {
			t.Fatal("the picker went with the tab")
		}
		ui.Cancel()
		answer(t, "Close", f.Done())
		gone()
	})

	t.Run("pickers by themselves", func(t *testing.T) {
		for title, p := range map[string]func(string) *Picker[string]{
			"One":   func(s string) *Picker[string] { return PickFile(w, s, "*.db") },
			"Write": func(s string) *Picker[string] { return PickSave(w, s, "*.csv") },
			"Where": func(s string) *Picker[string] { return PickFolder(w, s) },
		} {
			one := p(title)
			waitPicker(title)
			ui.Cancel()
			answer(t, title, one.Done())
			if path, ok := one.Wait(); ok {
				t.Errorf("%s: canceled, it gave %q", title, path)
			}
		}
	})

	t.Run("one button, and words of its own", func(t *testing.T) {
		// With nothing to fill in, the keyboard is in the form but on no
		// control: a button takes it only if the user asked the system.
		shown := func(n int) {
			t.Helper()
			until(t, "a form with nothing to fill in", func() bool { return ui.Controls() == n })
		}
		// The one button is OK, whichever way it is pressed.
		for what, leave := range map[string]func(){
			"Enter":      func() { ui.Key(ui.Return) },
			"Escape":     func() { ui.Key(ui.Escape) },
			"the button": func() { ui.Click(0) },
		} {
			f := Form(w, "About", Note("Version 1.2"), Buttons("Close"))
			shown(1)
			if got := ui.Text(0); got != "Close" {
				t.Fatalf("%s: the button says %q", what, got)
			}
			picture("one-button")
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
		shown(1)
		if got := ui.Text(0); got != "Go on" {
			t.Errorf("the second says %q", got)
		}
		one.Select()
		front(3)
		if ui.Text(1) != "Save" || ui.Text(2) != "Discard" {
			t.Errorf("the first says %q and %q", ui.Text(1), ui.Text(2))
		}
		picture("own-words")
		ui.SetText(0, "lost")
		ui.Key(ui.Escape)
		answer(t, "Escape", one.Done())
		if one.Wait() || who != "somebody" {
			t.Fatalf("Escape with a Cancel: %v, %q", one.Wait(), who)
		}
		two.Select()
		shown(1)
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
	})
}
