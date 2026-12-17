//go:build cgo && linux && !android && !quevu_nogui

// Package gtktest does to the forms on the screen what a user would do, so
// that the tests can be one. Only tests import it: unlike the rest of the
// module, it links GTK in.
package gtktest

/*
#cgo pkg-config: gtk+-3.0
#cgo CFLAGS: -Wall -Wno-deprecated-declarations
#include <stdlib.h>
#include "gtktest.h"
*/
import "C"

import "unsafe"

// The keys Key presses.
const (
	Tab    = 0xff09
	Return = 0xff0d
	Escape = 0xff1b
)

// do runs something in the loop of the window, also in the one of a picker.
func do(op C.int, i int, text string) (n int, out string) {
	s := C.CString(text)
	defer C.free(unsafe.Pointer(s))
	job := (*C.gt_job)(C.calloc(1, C.sizeof_gt_job))
	defer C.free(unsafe.Pointer(job))
	job.op, job.i, job.text = op, C.int(i), s
	C.gt_run(job)
	if job.out != nil {
		out = C.GoString(job.out)
		C.free(unsafe.Pointer(job.out))
	}
	return int(job.n), out
}

// Controls is how many controls the form in front has, or 0 without one.
// They are numbered from 0 in the order they are seen.
func Controls() int { n, _ := do(C.GT_CONTROLS, 0, ""); return n }

// Focused is the control with the keyboard, or -1.
func Focused() int { n, _ := do(C.GT_FOCUSED, 0, ""); return n }

// Text is what a control holds.
func Text(i int) string { _, s := do(C.GT_TEXT, i, ""); return s }

// SetText writes in a control, or chooses in a list.
func SetText(i int, s string) { do(C.GT_SET_TEXT, i, s) }

// Click presses a button.
func Click(i int) { do(C.GT_CLICK, i, "") }

// Key presses a key where the keyboard is.
func Key(key int) { do(C.GT_KEY, key, "") }

// Message is what the form in front complains about.
func Message() string { _, s := do(C.GT_MESSAGE, 0, ""); return s }

// Width and Height measure a control.
func Width(i int) int  { n, _ := do(C.GT_WIDTH, i, ""); return n }
func Height(i int) int { n, _ := do(C.GT_HEIGHT, i, ""); return n }

// InSight says whether the whole control can be seen.
func InSight(i int) bool { n, _ := do(C.GT_IN_SIGHT, i, ""); return n != 0 }

// Wheel turns the wheel a step over a control: 1 is down and -1, up.
func Wheel(i, step int) {
	if step < 0 {
		i = -i - 1
	}
	do(C.GT_WHEEL, i, "")
}

// Scrolled is how far the form in front is from its top.
func Scrolled() int { n, _ := do(C.GT_SCROLLED, 0, ""); return n }

// Resize changes the size of the window.
func Resize(width, height int) { do(C.GT_RESIZE, width<<16|height, "") }

// Minimize puts the window away.
func Minimize() { do(C.GT_MINIMIZE, 0, "") }

// Minimized says whether it is away.
func Minimized() bool { n, _ := do(C.GT_MINIMIZED, 0, ""); return n != 0 }

// Picker says whether there is a picker with that title.
func Picker(title string) bool { n, _ := do(C.GT_PICKER, 0, title); return n != 0 }

// Pick chooses a path in the picker on the screen, or writes a name.
func Pick(path string) { do(C.GT_PICK, 0, path) }

// PickerFile is what the picker on the screen has chosen.
func PickerFile() string { _, s := do(C.GT_PICKER_FILE, 0, ""); return s }

// Accept and Cancel press the buttons of the picker on the screen.
func Accept() { do(C.GT_ACCEPT, 0, "") }
func Cancel() { do(C.GT_CANCEL, 0, "") }
