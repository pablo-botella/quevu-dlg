//go:build cgo

package dlg

import (
	"image"
	"image/png"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"syscall"
	"testing"
	"time"
	"unsafe"

	"github.com/pablo-botella/quevu/qui"
)

// The tests open a real window and do with messages what a user would do.

var (
	user32 = syscall.NewLazyDLL("user32.dll")
	gdi32  = syscall.NewLazyDLL("gdi32.dll")

	procFindWindow     = user32.NewProc("FindWindowW")
	procFindWindowEx   = user32.NewProc("FindWindowExW")
	procGetClassName   = user32.NewProc("GetClassNameW")
	procSendMessage    = user32.NewProc("SendMessageW")
	procPostMessage    = user32.NewProc("PostMessageW")
	procIsVisible      = user32.NewProc("IsWindowVisible")
	procIsEnabled      = user32.NewProc("IsWindowEnabled")
	procShowWindow     = user32.NewProc("ShowWindow")
	procSetWindowPos   = user32.NewProc("SetWindowPos")
	procGetWindowRect  = user32.NewProc("GetWindowRect")
	procThreadID       = user32.NewProc("GetWindowThreadProcessId")
	procThreadInfo     = user32.NewProc("GetGUIThreadInfo")
	procGetDC          = user32.NewProc("GetDC")
	procReleaseDC      = user32.NewProc("ReleaseDC")
	procPrintWindow    = user32.NewProc("PrintWindow")
	procCreateDC       = gdi32.NewProc("CreateCompatibleDC")
	procCreateBitmap   = gdi32.NewProc("CreateCompatibleBitmap")
	procSelectObject   = gdi32.NewProc("SelectObject")
	procDeleteObject   = gdi32.NewProc("DeleteObject")
	procDeleteDC       = gdi32.NewProc("DeleteDC")
	procGetDIBits      = gdi32.NewProc("GetDIBits")
	testTitle          = "quevu-dlg test"
	formClass          = "QuevuDlgForm"
	wmSetText          = uintptr(0x000c)
	wmGetText          = uintptr(0x000d)
	wmKeyDown          = uintptr(0x0100)
	wmCommand          = uintptr(0x0111)
	wmClose            = uintptr(0x0010)
	wmMouseWheel       = uintptr(0x020a)
	emGetLineCount     = uintptr(0x00ba)
	wmChar             = uintptr(0x0102)
	emGetSel           = uintptr(0x00b0)
	emGetFirstLine     = uintptr(0x00ce)
	bmClick            = uintptr(0x00f5)
	cbSetCurSel        = uintptr(0x014e)
	cbShowDropdown     = uintptr(0x014f)
	cbGetDroppedState  = uintptr(0x0157)
	vkTab, vkReturn    = uintptr(0x09), uintptr(0x0d)
	vkEscape           = uintptr(0x1b)
	idOK, idCancelDlg  = uintptr(1), uintptr(2)
	swMinimize, swHide = uintptr(6), uintptr(0)
)

func wide(s string) uintptr {
	p, _ := syscall.UTF16PtrFromString(s)
	return uintptr(unsafe.Pointer(p))
}

func class(h uintptr) string {
	var buf [128]uint16
	n, _, _ := procGetClassName.Call(h, uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	return syscall.UTF16ToString(buf[:n])
}

func text(h uintptr) string {
	buf := make([]uint16, 2048)
	n, _, _ := procSendMessage.Call(h, wmGetText, uintptr(len(buf)), uintptr(unsafe.Pointer(&buf[0])))
	return syscall.UTF16ToString(buf[:n])
}

func setText(h uintptr, s string) {
	p, _ := syscall.UTF16PtrFromString(s)
	procSendMessage.Call(h, wmSetText, 0, uintptr(unsafe.Pointer(p)))
}

func press(h, vk uintptr) { procPostMessage.Call(h, wmKeyDown, vk, 0) }
func click(h uintptr)     { procPostMessage.Call(h, bmClick, 0, 0) }

func is(proc *syscall.LazyProc, h uintptr) bool {
	v, _, _ := proc.Call(h)
	return v != 0
}

func children(parent uintptr) (out []uintptr) {
	for h := uintptr(0); ; {
		if h, _, _ = procFindWindowEx.Call(parent, h, 0, 0); h == 0 {
			return out
		}
		out = append(out, h)
	}
}

// focused is the control with the keyboard on the thread of the window.
func focused(top uintptr) uintptr {
	tid, _, _ := procThreadID.Call(top, 0)
	var gi struct {
		size, flags                                  uint32
		active, focus, capture, menu, moveSize, care uintptr
		rc                                           [4]int32
	}
	gi.size = uint32(unsafe.Sizeof(gi))
	procThreadInfo.Call(tid, uintptr(unsafe.Pointer(&gi)))
	return gi.focus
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

// aForm is a form on the screen: its controls, in order, with the labels
// apart.
type aForm struct {
	box      uintptr
	labels   []uintptr
	controls []uintptr
}

func findForm(top uintptr) (f aForm) {
	for _, page := range children(top) {
		for _, h := range children(page) {
			if class(h) == formClass {
				f.box = h
			}
		}
	}
	return formOf(f.box)
}

// inFront is the form that can be seen, when there are several.
func inFront(top uintptr) aForm {
	for _, page := range children(top) {
		for _, h := range children(page) {
			if class(h) == formClass && is(procIsVisible, h) {
				return formOf(h)
			}
		}
	}
	return aForm{}
}

func formOf(box uintptr) (f aForm) {
	f.box = box
	if box != 0 {
		for _, h := range children(box) {
			if class(h) == "Static" {
				f.labels = append(f.labels, h)
			} else {
				f.controls = append(f.controls, h)
			}
		}
	}
	return f
}

// wordsOf is what some controls say.
func wordsOf(hs []uintptr) (out []string) {
	for _, h := range hs {
		out = append(out, text(h))
	}
	return out
}

// waitForm waits for a form with the keyboard on it.
func waitForm(t *testing.T, top uintptr) (f aForm) {
	t.Helper()
	until(t, "a form with the keyboard", func() bool {
		f = findForm(top)
		return len(f.controls) > 0 && focused(top) == f.controls[0]
	})
	return f
}

// message is what the form complains about.
func (f aForm) message() string { return text(f.labels[len(f.labels)-1]) }

// waitDialog waits for a picker of the system.
func waitDialog(t *testing.T, title string) (h uintptr) {
	t.Helper()
	until(t, "the picker "+title, func() bool {
		h, _, _ = procFindWindow.Call(wide("#32770"), wide(title))
		return h != 0 && is(procIsVisible, h)
	})
	// It takes the name it was given a moment after it is seen.
	time.Sleep(700 * time.Millisecond)
	return h
}

// pressDialog presses a button of a picker until the picker goes: one that
// has just been seen may not listen yet.
func pressDialog(t *testing.T, d, button uintptr) {
	t.Helper()
	for i := 0; is(procIsVisible, d); i++ {
		if i > 30 {
			t.Fatal("the picker does not go")
		}
		procPostMessage.Call(d, wmCommand, button, 0)
		time.Sleep(300 * time.Millisecond)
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

// shot writes a picture of a window if QUEVU_UI_SHOTS names a folder.
func shot(h uintptr, name string) {
	dir := os.Getenv("QUEVU_UI_SHOTS")
	if dir == "" {
		return
	}
	time.Sleep(400 * time.Millisecond)
	var rc [4]int32
	procGetWindowRect.Call(h, uintptr(unsafe.Pointer(&rc[0])))
	img := image.NewRGBA(image.Rect(0, 0, int(rc[2]-rc[0]), int(rc[3]-rc[1])))
	width, height := uintptr(img.Rect.Dx()), uintptr(img.Rect.Dy())
	screen, _, _ := procGetDC.Call(0)
	dc, _, _ := procCreateDC.Call(screen)
	bmp, _, _ := procCreateBitmap.Call(screen, width, height)
	old, _, _ := procSelectObject.Call(dc, bmp)
	procPrintWindow.Call(h, dc, 2)
	procSelectObject.Call(dc, old)
	header := struct {
		size          uint32
		width, height int32
		planes, bits  uint16
		rest          [6]uint32
	}{size: 40, width: int32(width), height: -int32(height), planes: 1, bits: 32}
	procGetDIBits.Call(dc, bmp, 0, height, uintptr(unsafe.Pointer(&img.Pix[0])), uintptr(unsafe.Pointer(&header)), 0)
	for i := 0; i+3 < len(img.Pix); i += 4 {
		img.Pix[i], img.Pix[i+2], img.Pix[i+3] = img.Pix[i+2], img.Pix[i], 0xff
	}
	procDeleteObject.Call(bmp)
	procDeleteDC.Call(dc)
	procReleaseDC.Call(0, screen)
	if f, err := os.Create(filepath.Join(dir, name+".png")); err == nil {
		png.Encode(f, img)
		f.Close()
	}
}

func TestForms(t *testing.T) {
	w := qui.NewWindow(testTitle)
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
	answer(t, "the window", ready)
	top, _, _ := procFindWindow.Call(0, wide(testTitle))

	dir := t.TempDir()
	db := filepath.Join(dir, "año & cía.db")
	if err := os.WriteFile(db, nil, 0o644); err != nil {
		t.Fatal(err)
	}

	url, method, retries, cache, path, out := "http://a", "GET", 3, true, db, dir
	ok := make(chan bool, 1)
	open := func() {
		go func() {
			ok <- Form(w, "Connection",
				Note("A note that is long enough to need more than one line when the window is narrow, and one when it is wide."),
				Input("Url", &url),
				Input("Method", &method, "GET", "POST"),
				Input("Retries", &retries),
				Input("Cache & carry", &cache),
				Password("Password", new("secret")),
				File("Database", &path, "*.db", "*.sqlite"),
				Folder("Output", &out),
			).Wait()
		}()
	}
	gone := func() bool { return findForm(top).box == 0 }
	// The controls of that form, in order.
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
	)

	t.Run("a form opened before Run", func(t *testing.T) {
		f := waitForm(t, top)
		select {
		case <-early.Done():
			t.Fatal("over before anybody answered")
		default:
		}
		setText(f.controls[0], "after")
		press(f.controls[0], vkReturn)
		if !early.Wait() || !early.Wait() || name != "after" {
			t.Fatalf("not accepted, or the name is %q", name)
		}
		until(t, "the tab gone", func() bool { return findForm(top).box == 0 })
	})

	t.Run("Select and Close", func(t *testing.T) {
		one := Form(w, "One", Input("Name", &name))
		f := waitForm(t, top)
		two := Form(w, "Two", Input("Name", &name))
		until(t, "the second in front", func() bool { return !is(procIsVisible, f.box) })
		one.Select()
		until(t, "the first back, with the keyboard", func() bool {
			return is(procIsVisible, f.box) && focused(top) == f.controls[0]
		})
		setText(f.controls[0], "lost")
		one.Close()
		two.Close()
		if one.Wait() || two.Wait() || name != "after" {
			t.Fatalf("closed is not canceled: %q", name)
		}
		one.Select()
		one.Close()
		until(t, "the tabs gone", func() bool { return findForm(top).box == 0 })
	})

	t.Run("OK writes the variables", func(t *testing.T) {
		open()
		f := waitForm(t, top)
		if len(f.controls) != cCancel+1 {
			t.Fatalf("%d controls", len(f.controls))
		}
		if text(f.controls[cURL]) != "http://a" || text(f.controls[cPath]) != db {
			t.Fatalf("opened with %q and %q", text(f.controls[cURL]), text(f.controls[cPath]))
		}
		shot(top, "form")
		press(f.controls[cURL], vkTab)
		until(t, "Tab to the list", func() bool { return focused(top) == f.controls[cMethod] })

		setText(f.controls[cURL], "http://ñ")
		procSendMessage.Call(f.controls[cMethod], cbSetCurSel, 1, 0)
		setText(f.controls[cRetries], "many")

		// Enter in an open list is for the list.
		procSendMessage.Call(f.controls[cMethod], cbShowDropdown, 1, 0)
		press(f.controls[cMethod], vkReturn)
		until(t, "the list closed", func() bool {
			v, _, _ := procSendMessage.Call(f.controls[cMethod], cbGetDroppedState, 0, 0)
			return v == 0
		})
		time.Sleep(100 * time.Millisecond)
		if m := f.message(); m != "" {
			t.Fatalf("Enter in the list pressed OK: %q", m)
		}

		// Not a number: the form says so, goes there and stays.
		click(f.controls[cCache])
		until(t, "the keyboard on the check box", func() bool { return focused(top) == f.controls[cCache] })
		press(f.controls[cCache], vkReturn)
		until(t, "the complaint", func() bool { return strings.HasPrefix(f.message(), "Retries: ") })
		until(t, "the keyboard on the bad field", func() bool { return focused(top) == f.controls[cRetries] })
		shot(top, "form-bad")
		if url != "http://a" || !cache {
			t.Fatal("variables written though the form was not accepted")
		}

		setText(f.controls[cRetries], "5")
		press(f.controls[cRetries], vkReturn)
		if !answer(t, "OK", ok) {
			t.Fatal("OK returned false")
		}
		if url != "http://ñ" || method != "POST" || retries != 5 || cache || path != db || out != dir {
			t.Fatalf("got %q %q %d %v %q %q", url, method, retries, cache, path, out)
		}
		until(t, "the tab gone", gone)
	})

	t.Run("Cancel touches nothing", func(t *testing.T) {
		for name, leave := range map[string]func(aForm){
			"Escape":         func(f aForm) { press(f.controls[cURL], vkEscape) },
			"the button":     func(f aForm) { click(f.controls[cCancel]) },
			"twice, then OK": func(f aForm) { click(f.controls[cCancel]); click(f.controls[cCancel]); click(f.controls[cOK]) },
			"after a click":  func(f aForm) { click(f.controls[cCache]); press(f.controls[cURL], vkEscape) },
		} {
			open()
			f := waitForm(t, top)
			setText(f.controls[cURL], "lost")
			leave(f)
			if answer(t, name, ok) || url != "http://ñ" || cache {
				t.Fatalf("%s: accepted, or the variables changed: %q %v", name, url, cache)
			}
			until(t, "the tab gone", gone)
		}
	})

	t.Run("the picker of a field", func(t *testing.T) {
		path = filepath.Join(dir, "not there", "either.db")
		open()
		f := waitForm(t, top)
		click(f.controls[cPathBrowse])
		d := waitDialog(t, "Database")
		if is(procIsEnabled, top) {
			t.Error("the window can be used under the picker")
		}
		pressDialog(t, d, idCancelDlg)
		until(t, "the window back", func() bool { return is(procIsEnabled, top) })
		if got := text(f.controls[cPath]); got != path {
			t.Fatalf("canceled, the field has %q", got)
		}

		setText(f.controls[cPath], db)
		click(f.controls[cPathBrowse])
		d = waitDialog(t, "Database")
		shot(d, "picker")
		setText(f.controls[cPath], "")
		pressDialog(t, d, idOK)
		until(t, "the path in the field", func() bool { return text(f.controls[cPath]) == db })

		setText(f.controls[cOut], "")
		setText(f.controls[cOut], dir)
		click(f.controls[cOutBrowse])
		d = waitDialog(t, "Output")
		setText(f.controls[cOut], "")
		pressDialog(t, d, idOK)
		until(t, "the folder in the field", func() bool { return strings.EqualFold(text(f.controls[cOut]), dir) })
		click(f.controls[cOK])
		if !answer(t, "OK", ok) || path != db {
			t.Fatalf("got %q", path)
		}
		until(t, "the tab gone", gone)
	})

	t.Run("a form in a small window scrolls to what has the keyboard", func(t *testing.T) {
		const noMoveNoZ = 0x0002 | 0x0004
		procSetWindowPos.Call(top, 0, 0, 0, 420, 320, noMoveNoZ)
		open()
		f := waitForm(t, top)
		inside := func(h uintptr) bool {
			var in, box [4]int32
			procGetWindowRect.Call(h, uintptr(unsafe.Pointer(&in[0])))
			procGetWindowRect.Call(f.box, uintptr(unsafe.Pointer(&box[0])))
			return in[1] >= box[1] && in[3] <= box[3]
		}
		if inside(f.controls[cCancel]) {
			t.Fatal("the form fits: nothing to test")
		}
		shot(top, "small-top")
		for i := cURL; i < cCancel; i++ {
			press(f.controls[i], vkTab)
			until(t, "Tab to the next control", func() bool { return focused(top) == f.controls[i+1] })
			until(t, "the control in sight", func() bool { return inside(f.controls[i+1]) })
		}
		shot(top, "small-bottom")
		press(f.controls[cCancel], vkReturn)
		if answer(t, "Enter on Cancel", ok) {
			t.Fatal("Enter on Cancel was OK")
		}
		until(t, "the tab gone", gone)
		procSetWindowPos.Call(top, 0, 0, 0, 1000, 600, noMoveNoZ)
	})

	t.Run("a memo", func(t *testing.T) {
		const noMoveNoZ = 0x0002 | 0x0004
		size := func(h uintptr) (width, height int32) {
			var rc [4]int32
			procGetWindowRect.Call(h, uintptr(unsafe.Pointer(&rc[0])))
			return rc[2] - rc[0], rc[3] - rc[1]
		}
		topOf := func(h uintptr) int32 {
			var rc [4]int32
			procGetWindowRect.Call(h, uintptr(unsafe.Pointer(&rc[0])))
			return rc[1]
		}
		lines := func(h uintptr) uintptr {
			n, _, _ := procSendMessage.Call(h, emGetLineCount, 0, 0)
			return n
		}
		notes, after := "one\r\ntwo", "x"
		f := Form(w, "Memo", Memo("Notes", &notes, 5), Input("After", &after))
		on := waitForm(t, top)
		memo, next := on.controls[0], on.controls[1]
		if got := text(memo); got != "one\r\ntwo" {
			t.Fatalf("opened with %q", got)
		}

		// It grows with the window, and stops shrinking at its lines.
		width, height := size(memo)
		procSetWindowPos.Call(top, 0, 0, 0, 1200, 800, noMoveNoZ)
		until(t, "the memo grown", func() bool {
			w, h := size(memo)
			return w == width+200 && h == height+200
		})
		shot(top, "memo")
		procSetWindowPos.Call(top, 0, 0, 0, 420, 240, noMoveNoZ)
		until(t, "the memo at its fewest lines", func() bool { _, h := size(memo); return h < height })
		_, least := size(memo)
		procSetWindowPos.Call(top, 0, 0, 0, 420, 200, noMoveNoZ)
		time.Sleep(200 * time.Millisecond)
		if _, h := size(memo); h != least {
			t.Errorf("a memo of %d high went down to %d", least, h)
		}

		// The wheel is for the form when the memo has nothing to move.
		at := topOf(memo)
		procSendMessage.Call(memo, wmMouseWheel, uintptr(0xff88)<<16, 0)
		if topOf(memo) >= at {
			t.Error("the wheel over a short text did not move the form")
		}
		procSendMessage.Call(memo, wmMouseWheel, uintptr(0x0078)<<16, 0)
		setText(memo, strings.Repeat("line\r\n", 60))
		at = topOf(memo)
		procSendMessage.Call(memo, wmMouseWheel, uintptr(0xff88)<<16, 0)
		if first, _, _ := procSendMessage.Call(memo, emGetFirstLine, 0, 0); first == 0 || topOf(memo) != at {
			t.Error("the wheel over a long text did not move the text alone")
		}
		procSetWindowPos.Call(top, 0, 0, 0, 1000, 600, noMoveNoZ)

		// A long line is folded, and comes out whole.
		long := strings.TrimSpace(strings.Repeat("word ", 120))
		setText(memo, long)
		if lines(memo) < 2 {
			t.Error("a long line is not folded")
		}

		// Enter is for the memo and Tab for the form. What the control
		// says to a dialog with some Escapes does not end it.
		press(memo, vkReturn)
		until(t, "the line started", func() bool { return text(memo) == "\r\n"+long })
		procSendMessage.Call(on.box, wmClose, 0, 0)
		press(memo, vkTab)
		until(t, "Tab to the next field", func() bool { return focused(top) == next })
		if got := text(memo); got != "\r\n"+long {
			t.Errorf("Tab left %q", got)
		}
		press(next, vkReturn)
		answer(t, "OK", f.Done())
		if !f.Wait() || notes != "\n"+long {
			t.Fatalf("got %q", notes)
		}
		until(t, "the tab gone", gone)
	})

	t.Run("a view", func(t *testing.T) {
		long := "first\n" + strings.Repeat("a line of a log\n", 80) + "last"
		f := Form(w, "View", View("", long, 5), Memo("Notes", new("mine"), 5), Input("Name", &name))
		on := waitForm(t, top)
		view, memo := on.controls[0], on.controls[1]
		if got := text(view); got != strings.ReplaceAll(long, "\n", "\r\n") {
			t.Fatalf("it shows %q", got)
		}
		var a, b [4]int32
		procGetWindowRect.Call(view, uintptr(unsafe.Pointer(&a[0])))
		procGetWindowRect.Call(memo, uintptr(unsafe.Pointer(&b[0])))
		if d := (a[3] - a[1]) - (b[3] - b[1]); d < -1 || d > 1 {
			t.Errorf("the height is not shared: %v and %v", a, b)
		}
		for _, h := range []uintptr{view, memo} {
			procSendMessage.Call(h, wmChar, 1, 0)
			sel, _, _ := procSendMessage.Call(h, emGetSel, 0, 0)
			if int(sel>>16) != len(text(h)) || sel&0xffff != 0 {
				t.Errorf("Ctrl+A selects %d to %d of %d", sel&0xffff, sel>>16, len(text(h)))
			}
		}
		procSendMessage.Call(view, wmChar, uintptr('x'), 0)
		if got := text(view); got != strings.ReplaceAll(long, "\n", "\r\n") {
			t.Error("the user wrote in it")
		}
		procSendMessage.Call(view, wmMouseWheel, uintptr(0xff88)<<16, 0)
		shot(top, "view")
		press(view, vkTab)
		until(t, "Tab out of it", func() bool { return focused(top) == memo })
		press(memo, vkTab)
		until(t, "Tab to the name", func() bool { return focused(top) == on.controls[2] })
		press(on.controls[2], vkReturn)
		answer(t, "OK", f.Done())
		if !f.Wait() {
			t.Fatal("not accepted")
		}
		until(t, "the tab gone", gone)

		// With nothing to write in, Enter is OK.
		f = Form(w, "View", View("Log", long, 5))
		on = waitForm(t, top)
		press(on.controls[0], vkReturn)
		answer(t, "Enter on a view", f.Done())
		if !f.Wait() {
			t.Fatal("Enter on a view was not OK")
		}
		until(t, "the tab gone", gone)
	})

	t.Run("long labels", func(t *testing.T) {
		height := func(h uintptr) int32 {
			var rc [4]int32
			procGetWindowRect.Call(h, uintptr(unsafe.Pointer(&rc[0])))
			return rc[3] - rc[1]
		}
		long := strings.TrimSpace(strings.Repeat("a label that goes on ", 5))
		check := false
		f := Form(w, "Labels", Input(long, &name), Input(long, &name).Wrap(),
			Input(long+" "+long, &check).Wrap(), Input(long+" "+long, &check), Input("Two\nlines", &name).Wrap())
		on := waitForm(t, top)
		shot(top, "labels")
		if one := height(on.labels[0]); height(on.labels[1]) < 2*one || height(on.controls[2]) < 2*one || height(on.labels[2]) != 2*one {
			t.Errorf("not folded: %d and %d high, one line is %d", height(on.labels[1]), height(on.controls[2]), one)
		}
		if a, b := height(on.controls[2]), height(on.controls[3]); a <= b {
			t.Errorf("a check box on one line is %d high, and folded %d", b, a)
		}
		if a, b := height(on.controls[0]), height(on.controls[1]); a != b {
			t.Errorf("the field grew with its label: %d, not %d", b, a)
		}
		var above, below [4]int32
		procGetWindowRect.Call(on.labels[1], uintptr(unsafe.Pointer(&above[0])))
		procGetWindowRect.Call(on.controls[2], uintptr(unsafe.Pointer(&below[0])))
		if above[3] > below[1] {
			t.Error("the label is over the next field")
		}
		f.Close()
		answer(t, "Close", f.Done())
		until(t, "the tab gone", gone)
	})

	t.Run("the window comes back for a form", func(t *testing.T) {
		for _, how := range []uintptr{swMinimize, swHide} {
			procShowWindow.Call(top, how)
			open()
			f := waitForm(t, top)
			until(t, "the window in sight", func() bool { return is(procIsVisible, top) })
			click(f.controls[cCancel])
			answer(t, "Cancel", ok)
			until(t, "the tab gone", gone)
		}
	})

	t.Run("pickers by themselves", func(t *testing.T) {
		type result struct {
			paths []string
			ok    bool
		}
		got := make(chan result, 1)
		one := func(p string, ok bool) { got <- result{[]string{p}, ok} }
		for _, c := range []struct {
			title string
			run   func(title string)
		}{
			{"One", func(s string) { one(PickFile(w, s, "*.db").Wait()) }},
			{"Several", func(s string) { p, ok := PickFiles(w, s).Wait(); got <- result{p, ok} }},
			{"Write", func(s string) { one(PickSave(w, s, "*.csv").Wait()) }},
			{"Where", func(s string) { one(PickFolder(w, s).Wait()) }},
		} {
			go c.run(c.title)
			d := waitDialog(t, c.title)
			pressDialog(t, d, idCancelDlg)
			if r := answer(t, c.title, got); r.ok {
				t.Errorf("%s: canceled, it gave %q", c.title, r.paths)
			}
		}

		// The box where a name is typed is the edit of the picker.
		typed := func(title, name string, run func(title string)) result {
			go run(title)
			d := waitDialog(t, title)
			box := uintptr(0)
			var walk func(uintptr)
			walk = func(h uintptr) {
				for _, c := range children(h) {
					if class(c) == "Edit" && is(procIsVisible, c) && box == 0 {
						box = c
					}
					walk(c)
				}
			}
			walk(d)
			setText(box, name)
			pressDialog(t, d, idOK)
			return answer(t, title, got)
		}
		second := filepath.Join(dir, "second.db")
		os.WriteFile(second, nil, 0o644)
		if r := typed("Pick one", db, func(s string) { one(PickFile(w, s, "*.db").Wait()) }); !r.ok || r.paths[0] != db {
			t.Errorf("one file: %q", r.paths)
		}
		r := typed("Pick two", `"`+db+`" "`+second+`"`, func(s string) { p, ok := PickFiles(w, s).Wait(); got <- result{p, ok} })
		if !r.ok || len(r.paths) != 2 {
			t.Errorf("two files: %q", r.paths)
		}
		r = typed("Save it", filepath.Join(dir, "report"), func(s string) { one(PickSave(w, s, "*.csv").Wait()) })
		if want := filepath.Join(dir, "report.csv"); !r.ok || r.paths[0] != want {
			t.Errorf("a file to write: %q, want %q", r.paths, want)
		}
	})

	t.Run("one button, and words of its own", func(t *testing.T) {
		// The one button is OK, whichever way it is pressed.
		for what, leave := range map[string]func(h uintptr){
			"Enter":      func(h uintptr) { press(h, vkReturn) },
			"Escape":     func(h uintptr) { press(h, vkEscape) },
			"the button": click,
		} {
			f := Form(w, "About", Note("Version 1.2"), Buttons("Close"))
			on := waitForm(t, top)
			if got := wordsOf(on.controls); len(got) != 1 || got[0] != "Close" {
				t.Fatalf("%s: the buttons are %q", what, got)
			}
			shot(top, "one-button")
			leave(on.controls[0])
			answer(t, what, f.Done())
			if !f.Wait() {
				t.Fatalf("%s: the one button was not OK", what)
			}
			until(t, "the tab gone", gone)
		}

		// With something to fill in, Escape accepts it too.
		who := "nobody"
		f := Form(w, "Who", Input("Name", &who), Buttons(""))
		on := waitForm(t, top)
		if got := wordsOf(on.controls[1:]); len(got) != 1 || got[0] != "OK" {
			t.Fatalf("the buttons are %q", got)
		}
		setText(on.controls[0], "somebody")
		press(on.controls[0], vkEscape)
		answer(t, "Escape", f.Done())
		if !f.Wait() || who != "somebody" {
			t.Fatalf("Escape on the one button: %v, %q", f.Wait(), who)
		}
		until(t, "the tab gone", gone)

		// Each form has its words: two at once do not mix them.
		one := Form(w, "One", Input("Name", &who), Buttons("Save", "Discard"))
		until(t, "the first", func() bool { return len(inFront(top).controls) == 3 })
		two := Form(w, "Two", Note("Two"), Buttons("Go on"))
		until(t, "the second in front", func() bool { return len(inFront(top).controls) == 1 })
		if got := wordsOf(inFront(top).controls); got[0] != "Go on" {
			t.Errorf("the second says %q", got)
		}
		one.Select()
		var a aForm
		until(t, "the first back", func() bool { a = inFront(top); return len(a.controls) == 3 })
		if got := wordsOf(a.controls[1:]); got[0] != "Save" || got[1] != "Discard" {
			t.Errorf("the first says %q", got)
		}
		shot(top, "own-words")
		setText(a.controls[0], "lost")
		press(a.controls[0], vkEscape)
		answer(t, "Escape", one.Done())
		if one.Wait() || who != "somebody" {
			t.Fatalf("Escape with a Cancel: %v, %q", one.Wait(), who)
		}
		two.Select()
		var b aForm
		until(t, "the second back", func() bool {
			b = inFront(top)
			return len(b.controls) == 1 && focused(top) == b.controls[0]
		})
		press(b.controls[0], vkReturn)
		answer(t, "Enter", two.Done())
		if !two.Wait() {
			t.Fatal("Enter on the one button was not OK")
		}
		until(t, "the tabs gone", gone)
	})

	t.Run("the end of the window is a cancel", func(t *testing.T) {
		open()
		f := waitForm(t, top)
		setText(f.controls[cURL], "lost")
		w.Quit()
		if err := answer(t, "Run", ran); err != nil {
			t.Fatal(err)
		}
		if answer(t, "the form", ok) || url != "http://ñ" {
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
