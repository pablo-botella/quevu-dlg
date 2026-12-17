package dlg

import "sync"

// Text is one of the few words this package puts on the screen by itself.
type Text int

const (
	TextOK         Text = iota // the button that accepts a form
	TextCancel                 // the button that leaves it
	TextBrowse                 // the button that opens a picker
	TextAllFiles               // the last entry of the list of file types
	TextNotWhole               // what was typed is not a whole number
	TextNotNumber              // what was typed is not a number
	TextOutOfRange             // the number does not fit in its variable
	TextNotTime                // what was typed is not a duration
	TextNoPicker               // the system could not open the picker
)

var (
	textsMu sync.Mutex
	texts   = map[Text]string{
		TextOK:         "OK",
		TextCancel:     "Cancel",
		TextBrowse:     "Browse...",
		TextAllFiles:   "All files",
		TextNotWhole:   "it has to be a whole number",
		TextNotNumber:  "it has to be a number",
		TextOutOfRange: "the number is out of range",
		TextNotTime:    "it has to be a duration, like 90s or 1h30m",
		TextNoPicker:   "the system could not open the picker",
	}
)

// SetText changes one of the words of this package, to show it in another
// language for instance. It counts from the next form or picker on.
func SetText(id Text, text string) {
	textsMu.Lock()
	texts[id] = text
	textsMu.Unlock()
}

func textOf(id Text) string {
	textsMu.Lock()
	defer textsMu.Unlock()
	return texts[id]
}
