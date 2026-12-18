package dlg

import (
	"errors"
	"io"
	"io/fs"
	"path/filepath"
	"testing"
)

// A path is opened as os does, everywhere.
func TestOpenAndCreateAPath(t *testing.T) {
	name := filepath.Join(t.TempDir(), "a file.txt")
	if _, err := Open(name); !errors.Is(err, fs.ErrNotExist) {
		t.Fatalf("a file that is not there: %v", err)
	}
	for _, text := range []string{"the first one, which is longer", "the second"} {
		f, err := Create(name)
		if err != nil {
			t.Fatal(err)
		}
		if _, err := io.WriteString(f, text); err != nil {
			t.Fatal(err)
		}
		if err := f.Close(); err != nil {
			t.Fatal(err)
		}
		f, err = Open(name)
		if err != nil {
			t.Fatal(err)
		}
		got, err := io.ReadAll(f)
		f.Close()
		if err != nil || string(got) != text {
			t.Fatalf("read %q, %v; want %q", got, err, text)
		}
	}
}
