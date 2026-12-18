//go:build cgo && (windows || ((linux || darwin) && !quevu_nogui))

package dlg

/*
#cgo CFLAGS: -Wall
#cgo windows CFLAGS: -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00
#cgo windows LDFLAGS: -lole32 -luuid -lshell32 -lgdi32 -luser32
#cgo darwin CFLAGS: -Wno-deprecated-declarations
#cgo darwin LDFLAGS: -framework Cocoa
#cgo linux,!android pkg-config: gtk+-3.0
#cgo linux,!android CFLAGS: -Wno-deprecated-declarations
#cgo linux,!android LDFLAGS: -ldl

#include <stdlib.h>
#include "dlg.h"
*/
import "C"

import (
	"runtime"
	"strings"
	"unsafe"

	"github.com/pablo-botella/quevu/qui"
)

// cstrings makes C strings and frees them all at once.
type cstrings []unsafe.Pointer

func (s *cstrings) of(text string) *C.char {
	// GTK takes nothing that is not UTF-8.
	p := C.CString(strings.ToValidUTF8(text, "\uFFFD"))
	*s = append(*s, unsafe.Pointer(p))
	return p
}

func (s *cstrings) free() {
	for _, p := range *s {
		C.free(p)
	}
}

// form opens the tab of a form. run attends to it until it is over, and
// says whether the user pressed OK.
func form(w *qui.Window, title string, fields []Field, b buttons) (tab *qui.HostTab, run func() bool) {
	var cs cstrings
	defer cs.free()
	var cancel *C.char // null: OK is the only button
	if !b.one {
		cancel = cs.of(b.cancel)
	}
	f := C.dlg_form_new(cs.of(b.ok), cancel, cs.of(textOf(TextBrowse)), cs.of(textOf(TextAllFiles)))
	for _, d := range fields {
		value := d.value
		if d.lines > 0 {
			value = withLineEnds(value)
		}
		C.dlg_form_add(f, C.int(d.kind), cs.of(d.label), cs.of(value))
		if d.wrap {
			C.dlg_form_wrap(f)
		}
		if d.lines > 0 {
			C.dlg_form_lines(f, C.int(d.lines))
		}
		for _, o := range d.options {
			C.dlg_form_option(f, cs.of(o))
		}
	}

	tab = w.OpenHost(title, C.dlg_form_guest(f))
	tab.Select()
	return tab, func() bool { return attend(tab, f, fields) }
}

// withLineEnds ends the lines of a text the way the control of a memo does.
func withLineEnds(text string) string {
	text = withoutCR(text)
	if runtime.GOOS == "windows" {
		text = strings.ReplaceAll(text, "\n", "\r\n")
	}
	return text
}

// withoutCR ends the lines of a text the way Go does.
func withoutCR(text string) string { return strings.ReplaceAll(text, "\r\n", "\n") }

// oneLine is a label to be read in the middle of a text.
func oneLine(label string) string { return strings.ReplaceAll(label, "\n", " ") }

func attend(tab *qui.HostTab, f *C.dlg_form, fields []Field) bool {
	var accepted []func()
	for ev, ok := tab.Next(); ok; ev, ok = tab.Next() {
		switch {
		case ev.Op == C.DLG_CANCEL:
			tab.Close()
		case ev.Op == C.DLG_OK:
			stores, bad, err := read(string(ev.Data), fields)
			if err != nil {
				complain(tab, f, bad, oneLine(fields[bad].label)+": "+err.Error())
				continue
			}
			accepted = stores
			tab.Close()
		case ev.Op >= C.DLG_BROWSE:
			at := int(ev.Op - C.DLG_BROWSE)
			browse(tab, f, at, oneLine(fields[at].label))
		}
	}
	// The tab is over, and nothing of the form runs any more.
	C.dlg_form_free(f)
	for _, store := range accepted {
		store()
	}
	return accepted != nil
}

// read gets what writes each variable from the values of a form, which end
// in a zero each. With an error, bad is the field it is about. Without one
// stores is not nil, even if there is nothing to write.
func read(values string, fields []Field) (stores []func(), bad int, err error) {
	stores = make([]func(), 0, len(fields))
	for i, d := range fields {
		var answer string
		answer, values, _ = strings.Cut(values, "\x00")
		if d.parse == nil {
			continue
		}
		if d.kind == kindMemo {
			answer = withoutCR(answer)
		}
		store, err := d.parse(answer)
		if err != nil {
			return nil, i, err
		}
		stores = append(stores, store)
	}
	return stores, 0, nil
}

func browse(tab *qui.HostTab, f *C.dlg_form, at int, label string) {
	b := (*C.dlg_browse)(C.calloc(1, C.sizeof_dlg_browse))
	defer C.free(unsafe.Pointer(b))
	b.form, b.field = f, C.int(at)
	if err := tab.Call(C.dlg_browse_fn(), unsafe.Pointer(b)); err == nil && b.failed != 0 {
		complain(tab, f, at, label+": "+textOf(TextNoPicker))
	}
}

// complain says what is wrong with a field. If the tab is gone there is
// nobody to tell.
func complain(tab *qui.HostTab, f *C.dlg_form, at int, text string) {
	var cs cstrings
	defer cs.free()
	c := (*C.dlg_complain)(C.calloc(1, C.sizeof_dlg_complain))
	defer C.free(unsafe.Pointer(c))
	c.form, c.field, c.text = f, C.int(at), cs.of(text)
	tab.Call(C.dlg_complain_fn(), unsafe.Pointer(c))
}

func pick(w *qui.Window, k kind, multi bool, title string, patterns []string) []string {
	if w == nil {
		return nil
	}
	var cs cstrings
	defer cs.free()
	p := (*C.dlg_pick)(C.calloc(1, C.sizeof_dlg_pick))
	defer C.free(unsafe.Pointer(p))
	p.kind = C.int(k)
	if multi {
		p.multi = 1
	}
	p.title, p.all_files = cs.of(title), cs.of(textOf(TextAllFiles))
	if n := len(patterns); n > 0 {
		p.patterns = (**C.char)(C.calloc(C.size_t(n), C.size_t(unsafe.Sizeof(p.title))))
		defer C.free(unsafe.Pointer(p.patterns))
		p.npatterns = C.int(n)
		list := unsafe.Slice(p.patterns, n)
		for i, s := range patterns {
			list[i] = cs.of(s)
		}
	}
	if w.Call(C.dlg_pick_fn(), unsafe.Pointer(p)) != nil || p.paths == nil {
		return nil
	}
	defer C.free(unsafe.Pointer(p.paths))
	var out []string
	for at := unsafe.Pointer(p.paths); *(*byte)(at) != 0; {
		s := C.GoString((*C.char)(at))
		out = append(out, s)
		at = unsafe.Add(at, len(s)+1)
	}
	return out
}
