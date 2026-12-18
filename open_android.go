//go:build android && cgo && !quevu_nogui

package dlg

/*
#include <stdlib.h>
#include "dlg.h"
*/
import "C"

import (
	"errors"
	"fmt"
	"io/fs"
	"os"
	"strings"
	"unsafe"
)

// openFile opens what the system names, and anything else as a path.
func openFile(name string, write bool) (*os.File, error) {
	if !strings.HasPrefix(name, "content://") {
		if write {
			return os.Create(name)
		}
		return os.Open(name)
	}
	mode := "r"
	if write {
		mode = "wt"
	}
	cname, cmode := C.CString(name), C.CString(mode)
	defer C.free(unsafe.Pointer(cname))
	defer C.free(unsafe.Pointer(cmode))
	var said *C.char
	fd := C.dlg_android_open(cname, cmode, &said)
	if fd >= 0 {
		return os.NewFile(uintptr(fd), name), nil
	}
	err := errors.New("the system did not open it")
	if said != nil {
		what := C.GoString(said)
		C.free(unsafe.Pointer(said))
		switch {
		case strings.Contains(what, "FileNotFoundException"):
			err = fmt.Errorf("%w: %s", fs.ErrNotExist, what)
		case strings.Contains(what, "SecurityException"):
			err = fmt.Errorf("%w: %s", fs.ErrPermission, what)
		default:
			err = errors.New(what)
		}
	}
	return nil, &fs.PathError{Op: "open", Path: name, Err: err}
}
