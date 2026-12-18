//go:build !(android && cgo && !quevu_nogui)

package dlg

import "os"

func openFile(name string, write bool) (*os.File, error) {
	if write {
		return os.Create(name)
	}
	return os.Open(name)
}
