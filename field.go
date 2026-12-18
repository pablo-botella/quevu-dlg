package dlg

import (
	"cmp"
	"errors"
	"fmt"
	"reflect"
	"slices"
	"strconv"
	"strings"
	"time"
)

// The kinds of field. The same numbers are in dlg.h.
type kind int

const (
	kindNote kind = iota
	kindText
	kindNumber
	kindPassword
	kindCheck
	kindList
	kindMemo
	kindView
	kindFile
	kindSave
	kindFolder
)

// kindButtons is not a line of the form but what its buttons say. It never
// reaches C, so it is not among the numbers of dlg.h.
const kindButtons kind = -1

// Field is one line of a form, or, made by Buttons, what its buttons say.
// The functions of this package make them.
type Field struct {
	kind    kind
	label   string
	value   string   // what the form opens with
	options []string // the choices of a list, the patterns of a file
	lines   int      // the fewest lines to show, of a memo or a view
	wrap    bool     // the label takes the lines it needs
	// parse reads what the user left in the field. It returns what writes
	// the variable, so that none is touched until all are good.
	parse func(text string) (store func(), err error)
}

// Wrap returns the field with its whole label in sight, in as many lines as
// it takes; it may have line ends of its own. Without it a label is one
// line, cut short where its place ends. It changes nothing in a Note, which
// is always whole, nor in Buttons.
func (f Field) Wrap() Field {
	f.wrap = true
	return f
}

// Input asks for the value of a variable. v points to it, and its type
// decides the control:
//
//   - a string is a line of text;
//   - an integer, a float or a time.Duration is a line of text that has to
//     be one;
//   - a bool is a check box.
//
// With choices it is a list to choose one from, and not a bool. A value
// the variable already has and is not among them is offered too.
//
// Types based on those are fine. With any other it panics, and so it does
// if a choice is not a value of the variable: both are mistakes in the
// program.
func Input(label string, v any, choices ...string) Field {
	p := reflect.ValueOf(v)
	if p.Kind() != reflect.Pointer || p.IsNil() {
		panic(fmt.Sprintf("dlg: Input %q needs a pointer to a variable, not %T", label, v))
	}
	e := p.Elem()
	f := Field{label: label, kind: kindNumber, parse: parser(e)}
	switch {
	case f.parse == nil:
		panic(fmt.Sprintf("dlg: Input %q cannot ask for a %s", label, e.Type()))
	case e.Kind() == reflect.Bool:
		f.kind = kindCheck
		if len(choices) > 0 {
			panic(fmt.Sprintf("dlg: Input %q is a bool and takes no choices", label))
		}
	case e.Kind() == reflect.String:
		f.kind = kindText
	}
	f.value = format(e)
	if len(choices) > 0 {
		f.kind = kindList
		for _, c := range choices {
			if _, err := f.parse(c); err != nil {
				panic(fmt.Sprintf("dlg: Input %q: choice %q: %v", label, c, err))
			}
		}
		f.options = slices.Clone(choices)
		if f.value != "" && !slices.Contains(choices, f.value) {
			f.options = slices.Insert(f.options, 0, f.value)
		}
	}
	return f
}

// Password asks for a line of text that is not shown.
func Password(label string, v *string) Field { return textField(kindPassword, label, v, nil) }

// Memo asks for a text of several lines. Long ones are folded to the width
// of the form, which is only for the eye: the lines of the text are the
// ones the user ended, and they end in \n whatever the system does.
//
// It takes the height the rest of the form leaves free, and lines is the
// fewest it shows, 3 at least. Enter starts a line there and does not
// accept the form.
func Memo(label string, v *string, lines int) Field {
	f := textField(kindMemo, label, v, nil)
	f.lines = max(lines, 3)
	return f
}

// View shows a text to read, select and copy, and asks for nothing. It
// takes its place as a Memo does: it is for what is too long for a Note.
func View(label, text string, lines int) Field {
	return Field{kind: kindView, label: label, value: text, lines: max(lines, 3)}
}

// File asks for the path of a file that exists, typed or picked. patterns
// are the files the picker shows, as in PickFile. Nobody checks a path
// that was typed.
func File(label string, v *string, patterns ...string) Field {
	return textField(kindFile, label, v, patterns)
}

// SaveFile asks for the path of a file to write, typed or picked.
func SaveFile(label string, v *string, patterns ...string) Field {
	return textField(kindSave, label, v, patterns)
}

// Folder asks for the path of a folder, typed or picked.
func Folder(label string, v *string) Field { return textField(kindFolder, label, v, nil) }

// Note is a text across the form, with nothing to fill in.
func Note(text string) Field { return Field{kind: kindNote, label: text} }

// Buttons gives the form the words of its buttons. With no cancel the form
// has only one button: Enter and Escape both press it, and so does Back on
// Android, and it is OK, with the fields read and checked as with any OK.
// A form with something to fill in had better keep Cancel. An empty text
// is the one of SetText. It is not a line of the form: it may go anywhere
// in the list, and if there are several the last one counts.
//
//	dlg.Form(w, "About", dlg.Note("Version 1.2"), dlg.Buttons("Close"))
//
// More than one cancel is a mistake in the program, and it panics.
func Buttons(ok string, cancel ...string) Field {
	if len(cancel) > 1 {
		panic(fmt.Sprintf("dlg: Buttons takes one cancel at most, not %d", len(cancel)))
	}
	return Field{kind: kindButtons, label: ok, options: slices.Clone(cancel)}
}

// buttons is what the buttons of a form say. With one there is no Cancel.
type buttons struct {
	ok, cancel string
	one        bool
}

// split takes what the buttons say out of the fields of a form. The lines
// are what is left, in the order the form numbers them. The texts left
// empty are the ones of SetText now.
func split(fields []Field) (lines []Field, b buttons) {
	b = buttons{ok: textOf(TextOK), cancel: textOf(TextCancel)}
	lines = make([]Field, 0, len(fields))
	for _, d := range fields {
		if d.kind != kindButtons {
			lines = append(lines, d)
			continue
		}
		b = buttons{ok: cmp.Or(d.label, textOf(TextOK)), one: len(d.options) == 0}
		if !b.one {
			b.cancel = cmp.Or(d.options[0], textOf(TextCancel))
		}
	}
	return lines, b
}

func textField(k kind, label string, v *string, options []string) Field {
	if v == nil {
		panic(fmt.Sprintf("dlg: field %q needs a pointer to a variable", label))
	}
	return Field{
		kind: k, label: label, value: *v, options: slices.Clone(options),
		parse: func(text string) (func(), error) { return func() { *v = text }, nil },
	}
}

var durationType = reflect.TypeFor[time.Duration]()

func format(e reflect.Value) string {
	switch {
	case e.Type() == durationType:
		return time.Duration(e.Int()).String()
	case e.Kind() == reflect.String:
		return e.String()
	case e.Kind() == reflect.Bool:
		return strconv.FormatBool(e.Bool())
	case e.CanInt():
		return strconv.FormatInt(e.Int(), 10)
	case e.CanUint():
		return strconv.FormatUint(e.Uint(), 10)
	default:
		return strconv.FormatFloat(e.Float(), 'g', -1, e.Type().Bits())
	}
}

// parser returns what reads a variable of the type of e, or nil if there
// is no way to ask for one.
func parser(e reflect.Value) func(string) (func(), error) {
	switch {
	case e.Type() == durationType:
		return func(s string) (func(), error) {
			d, err := time.ParseDuration(strings.TrimSpace(s))
			if err != nil {
				return nil, errors.New(textOf(TextNotTime))
			}
			return func() { e.SetInt(int64(d)) }, nil
		}
	case e.Kind() == reflect.String:
		return func(s string) (func(), error) { return func() { e.SetString(s) }, nil }
	case e.Kind() == reflect.Bool:
		return func(s string) (func(), error) { return func() { e.SetBool(s == "true") }, nil }
	case e.CanInt():
		return func(s string) (func(), error) {
			n, err := strconv.ParseInt(strings.TrimSpace(s), 10, e.Type().Bits())
			return func() { e.SetInt(n) }, numberError(err, TextNotWhole)
		}
	case e.CanUint() && e.Kind() != reflect.Uintptr:
		return func(s string) (func(), error) {
			s = strings.TrimSpace(s)
			n, err := strconv.ParseUint(s, 10, e.Type().Bits())
			// A negative number is a whole one that does not fit.
			if _, neg := strconv.ParseInt(s, 10, 64); err != nil && neg == nil {
				err = strconv.ErrRange
			}
			return func() { e.SetUint(n) }, numberError(err, TextNotWhole)
		}
	case e.CanFloat():
		return func(s string) (func(), error) {
			n, err := strconv.ParseFloat(strings.TrimSpace(s), e.Type().Bits())
			return func() { e.SetFloat(n) }, numberError(err, TextNotNumber)
		}
	}
	return nil
}

func numberError(err error, what Text) error {
	switch {
	case err == nil:
		return nil
	case errors.Is(err, strconv.ErrRange):
		return errors.New(textOf(TextOutOfRange))
	default:
		return errors.New(textOf(what))
	}
}
