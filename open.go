package dlg

import "os"

// Open opens to read a file that a picker gave. Where a picker gives a
// path it is os.Open. On Android a picker gives no path but the name the
// system has for the file, which starts with content:// and only the
// system opens: that is what Open is for. A program that opens what its
// pickers give with Open and Create runs the same everywhere.
//
// Such a name can be kept, in a configuration for instance: the system
// remembers that the user gave the file to the program, from one run to
// the next and with no window open, for as long as whoever has the file
// allows it. When it no longer does, the error is fs.ErrPermission, or
// fs.ErrNotExist if the file is gone.
//
// The file may not be one of a disk: Seek, Stat and the like may fail.
func Open(name string) (*os.File, error) { return openFile(name, false) }

// Create opens to write a file that PickSave gave, empty: what it had is
// lost. Where a picker gives a path it is os.Create. See Open.
func Create(name string) (*os.File, error) { return openFile(name, true) }
