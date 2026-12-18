// Package dlg asks the user for a few things in a quevu window: a form in
// a tab of its own, and the file and folder pickers of the system.
//
//	f := dlg.Form(w, "Connection",
//		dlg.Input("Url", &cfg.URL),
//		dlg.Input("Retries", &cfg.Retries),
//		dlg.Input("Method", &cfg.Method, "GET", "POST"),
//		dlg.Input("Use cache", &cfg.Cache),
//		dlg.File("Database", &cfg.Path, "*.db", "*.sqlite"),
//		dlg.Folder("Output", &cfg.OutDir),
//	)
//	if f.Wait() {
//		start(cfg)
//	}
//
// A form is a list of variables. The type of each one decides how it is
// asked for, and the form lays itself out. With OK the variables get what
// the user typed, with Cancel none is touched.
//
// What a value should look like is the application's business. If one is
// not good, open the form again with a Note that says so: the variables
// still hold what was typed.
//
// Nothing here waits by itself. Opening a form or a picker returns at
// once, with something that has two ways to learn the answer: Wait, to go
// on step by step, and Done, a channel to select on. Wait belongs in a
// goroutine that can wait: the function of a verb, of a menu entry or of
// OnReady is fine; the one that has to call Run is not, before it does.
//
// It works on Windows, Linux, macOS and Android, in a build with cgo. On
// Android there are no pickers yet: they answer as a user who cancels, and
// the path of a field of a file or a folder is written by hand. Anywhere
// else, and with no window, the answer is always the one of a user who
// cancels.
package dlg

import "github.com/pablo-botella/quevu/qui"

// FormTab is a form that was opened.
type FormTab struct {
	tab  *qui.HostTab // nil if there is nothing to show it
	done chan struct{}
	ok   bool // written before done is closed
}

// Form opens a tab with the fields given and the buttons OK and Cancel, or
// the ones of Buttons, and brings it to the front: if a picker is on the
// screen, when the picker is closed. Enter is OK and Escape is Cancel. If
// the window is hidden or minimized, it comes back. The user can go to
// other tabs and return: the form waits for them as they left it.
//
// It may be called before Run: the form is there when the window opens.
//
// OK is not accepted while a number is not one: the form says so and
// stays.
//
// The variables are read before Form returns, and written just before Done
// is closed, if the user pressed OK. Between the two nobody else should
// write them, nor read them without having waited.
func Form(w *qui.Window, title string, fields ...Field) *FormTab {
	f := &FormTab{done: make(chan struct{})}
	lines, b := split(fields)
	var run func() bool
	if w != nil {
		f.tab, run = form(w, title, lines, b)
	}
	if f.tab == nil {
		close(f.done)
		return f
	}
	go func() {
		f.ok = run()
		close(f.done)
	}()
	return f
}

// Done is closed when the form is over, whatever the cause.
func (f *FormTab) Done() <-chan struct{} { return f.done }

// Wait waits for the form to be over. It returns true if the user pressed
// OK, with every variable updated; and false, with none touched, if the
// user canceled, the form or the window was closed or there is no window.
// It may be called as many times as needed: the answer is the same.
func (f *FormTab) Wait() bool {
	<-f.done
	return f.ok
}

// Select brings the form to the front. With it an application can show
// again the form it already has instead of opening another.
func (f *FormTab) Select() {
	if f.tab != nil {
		f.tab.Select()
	}
}

// Close closes the form, as if the user canceled, even one with a single
// button. It does not wait. If the user had already pressed OK, the answer
// is still OK; and if a picker of the form is open, the form goes when it
// does.
func (f *FormTab) Close() {
	if f.tab != nil {
		f.tab.Close()
	}
}

// Picker is a picker of the system that was opened. T is what it gives:
// a path, or a list of them.
//
// On Android it gives no path but the name the system has for the file,
// which starts with content://: Open and Create open it, as they open a
// path anywhere else.
//
// While it is on the screen the window cannot be used, unless the window
// is hidden or minimized: then the picker stands by itself. There is no
// way to close it from the program. One opened while another is on the
// screen comes after it.
type Picker[T any] struct {
	done  chan struct{}
	value T
	ok    bool
}

// Done is closed when the picker is over.
func (p *Picker[T]) Done() <-chan struct{} { return p.done }

// Wait waits for the picker to be over and returns what the user chose. It
// returns false if the user canceled or the window is not open: before
// Run there is nothing to show a picker on. It may be called as many times
// as needed.
func (p *Picker[T]) Wait() (T, bool) {
	<-p.done
	return p.value, p.ok
}

// PickFile asks for a file that exists. patterns are the files to show,
// like "*.db"; the user can always ask to see them all. Not on Android:
// the picker of the system has no such choice, and a file that its owner
// takes for another kind cannot be picked. With no patterns all are shown.
func PickFile(w *qui.Window, title string, patterns ...string) *Picker[string] {
	return open(w, kindFile, false, title, patterns, first)
}

// PickFiles is PickFile for one or more files.
func PickFiles(w *qui.Window, title string, patterns ...string) *Picker[[]string] {
	return open(w, kindFile, true, title, patterns, func(paths []string) []string { return paths })
}

// PickSave asks where to write a file. If it exists the user has already
// agreed to replace it. A name typed with no extension gets the one of the
// first pattern.
func PickSave(w *qui.Window, title string, patterns ...string) *Picker[string] {
	return open(w, kindSave, false, title, patterns, first)
}

// PickFolder asks for a folder. On Android there is no such picker, and
// the answer is the one of a user who cancels.
func PickFolder(w *qui.Window, title string) *Picker[string] {
	return open(w, kindFolder, false, title, nil, first)
}

func first(paths []string) string { return paths[0] }

// open opens a picker. value makes the answer out of the paths chosen, of
// which there is at least one.
func open[T any](w *qui.Window, k kind, multi bool, title string, patterns []string, value func([]string) T) *Picker[T] {
	p := &Picker[T]{done: make(chan struct{})}
	if w == nil {
		close(p.done)
		return p
	}
	patterns = append([]string(nil), patterns...)
	go func() {
		defer close(p.done)
		if paths := pick(w, k, multi, title, patterns); len(paths) > 0 {
			p.value, p.ok = value(paths), true
		}
	}()
	return p
}
