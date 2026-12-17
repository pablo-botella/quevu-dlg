//go:build cgo && darwin && !quevu_nogui

// Package cocoatest does to the forms on the screen what a user would do,
// so that the tests can be one. Only tests import it.
package cocoatest

/*
#cgo CFLAGS: -Wall -Wno-deprecated-declarations
#cgo LDFLAGS: -framework Cocoa
#include <stdlib.h>
#include "cocoatest.h"
*/
import "C"

import "unsafe"

// The keys Key presses.
const (
	Tab     = 0x09
	BackTab = 0x19
	Return  = 0x0d
	Escape  = 0x1b
)

// do runs something in the loop of the window, also in the one of a picker.
func do(op C.int, i int, text string) (n int, out string) {
	s := C.CString(text)
	defer C.free(unsafe.Pointer(s))
	job := (*C.ct_job)(C.calloc(1, C.sizeof_ct_job))
	defer C.free(unsafe.Pointer(job))
	job.op, job.i, job.text = op, C.int(i), s
	C.ct_run(job)
	if job.out != nil {
		out = C.GoString(job.out)
		C.free(unsafe.Pointer(job.out))
	}
	return int(job.n), out
}

// Controls is how many controls the form in front has, or 0 without one.
// They are numbered from 0 in the order they are seen.
func Controls() int { n, _ := do(C.CT_CONTROLS, 0, ""); return n }

// Focused is the control with the keyboard, or -1.
func Focused() int { n, _ := do(C.CT_FOCUSED, 0, ""); return n }

// Text is what a control holds.
func Text(i int) string { _, s := do(C.CT_TEXT, i, ""); return s }

// SetText writes in a control, or chooses in a list.
func SetText(i int, s string) { do(C.CT_SET_TEXT, i, s) }

// Click presses a button.
func Click(i int) { do(C.CT_CLICK, i, "") }

// Key presses a key where the keyboard is.
func Key(key int) { do(C.CT_KEY, key, "") }

// Command presses a letter with Command.
func Command(letter rune) { do(C.CT_COMMAND, int(letter), "") }

// Message is what the form in front complains about.
func Message() string { _, s := do(C.CT_MESSAGE, 0, ""); return s }

// Height and Width are the size of a control.
func Height(i int) int { n, _ := do(C.CT_HEIGHT, i, ""); return n }
func Width(i int) int  { n, _ := do(C.CT_WIDTH, i, ""); return n }

// InSight says whether the whole control is seen.
func InSight(i int) bool { n, _ := do(C.CT_IN_SIGHT, i, ""); return n != 0 }

// Resize gives the window a size.
func Resize(w, h int) { do(C.CT_RESIZE, w<<16|h, "") }

// Picker says whether there is a picker with that title.
func Picker(title string) bool { n, _ := do(C.CT_PICKER, 0, title); return n != 0 }

// Cancel leaves the picker.
func Cancel() { do(C.CT_CANCEL, 0, "") }
