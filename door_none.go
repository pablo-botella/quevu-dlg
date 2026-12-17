//go:build !(cgo && (windows || (((linux && !android) || darwin) && !quevu_nogui)))

package dlg

import "github.com/pablo-botella/quevu/qui"

// Where there is nothing to ask with, nobody answers.

func form(*qui.Window, string, []Field) (*qui.HostTab, func() bool) { return nil, nil }

func pick(*qui.Window, kind, bool, string, []string) []string { return nil }
