//go:build cgo && android && !quevu_nogui

// Package droidtest does to the forms on the screen what a user would do,
// so that the tests can be one, on Android. It is gtktest for a phone:
// everything goes through the Call of the window. Only tests import it.
package droidtest

/*
#cgo LDFLAGS: -landroid
#include <stdlib.h>
#include "droidtest.h"
*/
import "C"

import (
	"fmt"
	"time"
	"unsafe"
)

// The keys Key presses, as Android calls them.
const (
	Back   = 4
	Tab    = 61
	Enter  = 66
	Escape = 111
)

var call func(fn, ctx unsafe.Pointer) error

// Use gives the Call of the window: the rest goes through it. A window
// that is over has nothing in sight.
func Use(c func(fn, ctx unsafe.Pointer) error) { call = c }

func do(op C.int, i int, text string) (n int, out string) {
	s := C.CString(text)
	defer C.free(unsafe.Pointer(s))
	job := (*C.dt_job)(C.calloc(1, C.sizeof_dt_job))
	defer C.free(unsafe.Pointer(job))
	job.op, job.i, job.text, job.n = op, C.int(i), s, -1
	if err := call(C.dt_fn(), unsafe.Pointer(job)); err != nil {
		if op == C.DT_CONTROLS || op == C.DT_FORMS {
			return 0, ""
		}
		return -1, ""
	}
	if job.out != nil {
		out = C.GoString(job.out)
		C.free(unsafe.Pointer(job.out))
	}
	return int(job.n), out
}

// Controls is how many controls the form in sight has, or 0 without one.
// They are numbered from 0 in the order they are seen.
func Controls() int { n, _ := do(C.DT_CONTROLS, 0, ""); return n }

// Forms is how many forms the window has, in sight or behind.
func Forms() int { n, _ := do(C.DT_FORMS, 0, ""); return n }

// Focused is the control with the keyboard, or -1.
func Focused() int { n, _ := do(C.DT_FOCUSED, 0, ""); return n }

// Text is what a control holds, or says.
func Text(i int) string { _, s := do(C.DT_TEXT, i, ""); return s }

// SetText writes in a control, or chooses in a list.
func SetText(i int, s string) { do(C.DT_SET_TEXT, i, s) }

// Click presses a button, or a check box.
func Click(i int) { do(C.DT_CLICK, i, "") }

// Focus gives the keyboard to a control.
func Focus(i int) bool { n, _ := do(C.DT_FOCUS, i, ""); return n == 1 }

// Checked says whether a check box is ticked.
func Checked(i int) bool { n, _ := do(C.DT_CHECKED, i, ""); return n == 1 }

// Kind is what a control is: text, number, password, memo, list, check,
// view or button; digits for a number whose keyboard has no sign or point.
func Kind(i int) string { _, s := do(C.DT_KIND, i, ""); return s }

// Message is what the form in sight complains about: next to a field, or
// in its own line.
func Message() string { _, s := do(C.DT_MESSAGE, 0, ""); return s }

// Width and Height measure a control; Width(-1) is the width of the form.
func Width(i int) int  { n, _ := do(C.DT_WIDTH, i, ""); return n }
func Height(i int) int { n, _ := do(C.DT_HEIGHT, i, ""); return n }

// InSight says whether the whole control can be seen.
func InSight(i int) bool { n, _ := do(C.DT_IN_SIGHT, i, ""); return n == 1 }

// Lines is how many lines the label of a control takes, and Cut whether
// it is cut short.
func Lines(i int) int { n, _ := do(C.DT_LINES, i, ""); return n }
func Cut(i int) bool  { n, _ := do(C.DT_CUT, i, ""); return n == 1 }

// Turn asks for the screen sideways, or as the system has it.
func Turn(sideways bool) { do(C.DT_TURN, b(sideways), "") }

// Sideways says whether the screen is.
func Sideways() bool { n, _ := do(C.DT_SIDEWAYS, 0, ""); return n == 1 }

// Night asks for dark colors for the program, or those of the system. It
// says false where Android cannot do it for one program: before 12.
func Night(on bool) bool { n, _ := do(C.DT_NIGHT, b(on), ""); return n == 1 }

// Dark says whether the colors are.
func Dark() bool { n, _ := do(C.DT_DARK, 0, ""); return n == 1 }

// Colors are those of the line where the form in sight complains, and of
// the form behind it, as RGB; with no form, both are 0.
func Colors() (line, back uint32) {
	_, s := do(C.DT_COLORS, 0, "")
	fmt.Sscanf(s, "%x %x", &line, &back)
	return line, back
}

// Key presses a key where the keyboard is, as a keyboard on the screen
// would; Back is the one of the system. What it does comes after. A window
// drops the keys it gets while it has not got the keyboard, as while the
// system turns it: Key waits for the keyboard first, for a while.
func Key(code int) {
	for i := 0; i < 500; i++ {
		if n, _ := do(C.DT_KEY, code, ""); n != 0 {
			return
		}
		time.Sleep(10 * time.Millisecond)
	}
}

func b(v bool) int {
	if v {
		return 1
	}
	return 0
}
