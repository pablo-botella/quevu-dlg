# quevu-dlg - agent notes

Go package `github.com/pablo-botella/quevu-dlg`, imported as `dlg`: forms
and file pickers for a window of `github.com/pablo-botella/quevu/qui`.
`Form` opens a form and returns a `*FormTab`; `PickFile`, `PickFiles`,
`PickSave` and `PickFolder` open a picker and return a `*Picker[T]`. Both
have `Wait` and `Done`. The fields of a form are made by `Input`,
`Password`, `Memo`, `File`, `SaveFile`, `Folder`, `Note` and `View`, and `.Wrap()` on any of them lets a long label
take several lines. `SetText` changes the
words the package shows. `Buttons`, in the same list, gives one form the
words of its buttons, or a single button. It is a `Field` of a kind that
never reaches C: `Form` takes it out first, so the numbers of the fields
in C (`DLG_BROWSE + i`, the values of OK) do not move.

On Android the form lives in Java: `android/java`, which
`android/classes.sh` turns into `quevu_android.dex`, the file `quevu-apk`
puts in the package. `dlg_android.c` speaks for the program and finds that
class and its methods by their names: do not rename them. The tests reach
the form through `internal/droidtest`, as through `internal/gtktest` on
Linux; it knows the form by the name of its class, `Form$Page`.

The pickers of Android are in `Pick.java`, and `Form.java` uses it for the
button of a file. A picker there is another program: `dlg_android.c` opens
it with `start` of `quevu_android`, holds the call and releases it with
the answer. `Open` and `Create` (`open_android.go`) reach Java with no
window through `quevu_android_java` of `quevu_guest.h`: it needs quevu
v0.0.5 or later. No test can answer a picker of the system: the
tests leave one open and end the window, and the rest is tried by hand.

- Never call `Wait` on the goroutine that has to call `Run` before it
  does: the window would never open and the answer would never come.
- There is no validation by callback and no layout to set: both are left
  out on purpose. See below for what to do instead.

## Forms

`Form(w, title, fields...)` opens a tab with the fields and the buttons OK
and Cancel, and brings it to the front: if a picker is on the screen, when
the picker is closed. If the window is hidden or minimized, it comes back.
The user can go to other tabs and return: the form is as they left it.
Enter is OK, but for a `Memo`, where it starts a line, and Escape is
Cancel.

| Field | What it asks for |
|---|---|
| `Input(label, &v)` | Decided by the type of `v`: a line for a string, a number or a `time.Duration`; a check box for a bool |
| `Input(label, &v, choices...)` | One of a list |
| `Password(label, &s)` | A line that is not shown |
| `Memo(label, &s, lines)` | A text of several lines |
| `File(label, &s, patterns...)` | The path of a file that exists, typed or picked |
| `SaveFile(label, &s, patterns...)` | The path of a file to write, typed or picked |
| `Folder(label, &s)` | The path of a folder, typed or picked |
| `Note(text)` | Nothing: it is a text across the form |
| `View(label, text, lines)` | Nothing: it is a longer text, to read, select and copy |

Integers of any size, unsigned ones and floats are numbers, and types
based on all of these work too. A value that a variable already has and is
not among its choices is offered as one more. With a type it cannot ask
for, `Input` panics: it is a mistake in the program.

A `Memo` or a `View` takes all the width, and the height the rest of the form leaves
free; with several, they share it. `lines` is the fewest it shows, 3 at
least: if that does not fit in the window, the form scrolls. Long lines are
folded to the width, which is only for the eye. In the variable there are
the lines the user ended, with `\n` and never `\r\n`.

A label is one line, cut short if it is too long. `Wrap` shows it whole, in
the lines it takes: `Input(label, &v).Wrap()`. It may have `\n` of its own.

What a `View` shows is fixed when the form opens.

The picker of a field opens where the path in it points, or in the nearest
folder that exists on the way there. Nobody checks a path that was typed.

### The buttons

`Buttons(ok, cancel...)` gives a form the words of its buttons. It goes in
the list of fields, anywhere, but it is not a line of the form:

```go
dlg.Form(w, "Connection", dlg.Input("Url", &cfg.URL), dlg.Buttons("Connect", "Not now"))
dlg.Form(w, "About", dlg.Note("Version 1.2"), dlg.Buttons("Close"))
```

With no cancel the form has one button. Enter and Escape both press it, and
so does Back on Android, and it is OK: the fields are read and checked, and
`Wait` says true. That is for a form to read; one with something to fill in had
better keep Cancel. `Close`, or the end of the window, is still a no. An
empty text is the one of `SetText`, and if there are several `Buttons` the
last one counts. Each form keeps its own words: two open at once can say
different things.

### The answer

Opening a form returns at once. What it returns has:

| | |
|---|---|
| `Wait() bool` | Waits for the answer: true with OK, false with anything else |
| `Done() <-chan struct{}` | Closed when the form is over, to `select` on |
| `Select()` | Brings the form to the front again |
| `Close()` | Closes it, as if the user canceled |

The variables are read before `Form` returns and written just before
`Done` is closed. With OK all of them are, and otherwise none. In between
nobody else should write them, nor read them without having waited.

```go
select {
case <-f.Done():
	if f.Wait() { // the answer is there: it returns at once
		start(cfg)
	}
case <-ctx.Done():
	f.Close()
}
```

### Where to wait

`Wait` belongs in a goroutine that can wait. The functions of the menu
entries, of the verbs and of `OnReady` run on their own, so they are fine.
The goroutine that has to call `Run` is not, before it does: the window
would never open.

`Form` itself can be called before `Run`. The form is there when the window
opens:

```go
f := dlg.Form(w, "Connection", dlg.Input("Url", &cfg.URL))
go func() {
	if f.Wait() {
		start(cfg)
	} else {
		w.Quit()
	}
}()
err := w.Run()
```

### Values that are not good

A number that is not one, or does not fit in its variable, is not accepted:
the form says so, goes to the field and stays. Anything else is for the
program to say. The variables still have what the user typed, so it is
enough to ask again:

```go
note := "Where to connect to."
for {
	f := dlg.Form(w, "Connection", dlg.Note(note), dlg.Input("Url", &cfg.URL))
	if !f.Wait() {
		return
	}
	if cfg.URL != "" {
		break
	}
	note = "The url cannot be empty."
}
```

## Pickers

```go
path, ok := dlg.PickFile(w, "Open database", "*.db", "*.sqlite").Wait()
```

| Function | What `Wait` returns |
|---|---|
| `PickFile(w, title, patterns...)` | `string`: a file that exists |
| `PickFiles(w, title, patterns...)` | `[]string`: one or more of them |
| `PickSave(w, title, patterns...)` | `string`: a file to write. If it exists, the user agreed to replace it |
| `PickFolder(w, title)` | `string`: a folder |

`Wait` returns the answer and whether there is one. `Done` is as in a form.
The patterns say which files to show, and the user can always ask to see
them all (not on Android: see below). A name to write typed with no extension gets the one of the first
pattern.

While a picker is on the screen the window cannot be used, though it goes
on showing what happens; and `Quit` waits until the picker is closed. If
the window is hidden or minimized the picker stands by itself. Pickers come
one at a time. Before `Run` there is nothing to show one on, and the answer
is no at once.

On Android the pickers are the ones of the system, and they give no
paths: what the user picks comes as the name the system has for it, which
starts with `content://` and only the system opens. `dlg.Open` and
`dlg.Create` open it:

```go
name, ok := dlg.PickFile(w, "Open database", "*.db").Wait()
if !ok {
	return
}
f, err := dlg.Open(name) // os.Open, where a picker gives a path
```

| Function | What it is |
|---|---|
| `Open(name)` | `os.Open`, for what `PickFile`, `PickFiles` or a `File` field gave |
| `Create(name)` | `os.Create`, for what `PickSave` or a `SaveFile` field gave: the file is left empty |

A program that opens what its pickers give with these two runs the same on
every system. On Android:

- **The name can be kept**, in a configuration for instance. The system
  remembers that the user gave that file to the program, from one run to
  the next, and `Open` works with no window open. It lasts while whoever
  has the file allows it: after that the error is `fs.ErrPermission`, or
  `fs.ErrNotExist` if the file is gone.
- **It is a name, not a path.** `os.Open`, `filepath` and what takes a
  path, as a database driver does, do not know it. The file may not be
  one of a disk: `Seek` and `Stat` may fail.
- **A pattern chooses by the kind of file**, where the system knows the
  extension; with one it does not know, every file is shown. The user
  cannot ask to see them all, as elsewhere: the picker of the system has no
  such choice, and a file that its owner takes for another kind cannot be
  picked. With no patterns all are shown. The title is not shown: the
  picker of the system has its own.
- **To write, the user types the name.** With an extension the system
  knows it is added by itself; otherwise the name starts with it.
- **There is no picker of folders.** What the system gives for one is not
  a file to open: `PickFolder` answers at once, as a user who cancels, and
  a `Folder` field has no button, only its text.

## Language

The package shows very few words of its own, in English. `SetText` changes
them, from the next form or picker on; the buttons of one form alone take
theirs from `Buttons`:

```go
dlg.SetText(dlg.TextCancel, "Cancelar")
dlg.SetText(dlg.TextBrowse, "Examinar...")
```

They are `TextOK`, `TextCancel`, `TextBrowse`, `TextAllFiles`,
`TextNotWhole`, `TextNotNumber`, `TextOutOfRange`, `TextNotTime` and
`TextNoPicker`. The pickers are the ones of the system and speak its
language.

## Systems

It works on Windows, Linux, macOS and Android, in a build with cgo, which
needs a C compiler: the same as the window of quevu. Anywhere else it builds
and nothing is shown: every answer is the one of a user who cancels.

| System | Made with | Tried |
|---|---|---|
| Windows | The controls of the system | By hand and by its tests |
| Linux | GTK 3 | By its tests |
| macOS | Cocoa | Only by its tests, in the automated run of the repository: nobody has sat in front of it yet |
| Android | The views of the system | By its tests, in emulators of Android 8 and 16 and on a phone with Android 16. The pickers, by hand in the two emulators |

On Linux it is made with GTK 3. To build it needs its headers
(`libgtk-3-dev` on Debian and what comes from it), as the window does. It
is not linked in: it is loaded with the first form or picker, so the
program also starts on a machine that has none. With the tag `quevu_nogui`
neither the window nor this is built.

On macOS there is nothing to install besides the command line tools of
Xcode. The Tab key stops at buttons, lists and boxes to tick only if the user
has asked the system for it (Keyboard navigation, in its settings); Enter
and Escape always answer the form.

On Android the form comes in the package that `quevu-apk` makes, as the
window does: its Java classes are in `quevu_android.dex`. A phone is
narrow, so each label goes above its field, and the form scrolls up and
down. Each field brings the keyboard it needs, the one of numbers or the
one of a password, and its key to go on takes the user to the next field;
the field being written stays in sight above the keyboard. Back is Cancel,
or the one button of a form that has only one.
With a keyboard with keys, Enter and Escape answer the form as anywhere
else. What is wrong with a field shows next to it. Turning the phone, or
changing its colors or the size of its letters, keeps what was written and
where the keyboard was. With no pickers yet, a field of a file or a folder
has no button: its path is written by hand.

## Tests

`go test` opens real windows and takes the keyboard while it lasts, about
half a minute. On macOS they run when `alpha` is pushed
(`.github/workflows/macos.yml`), which keeps pictures of the form and of a
picker. On Linux it can be given a display of its own, where a
window manager has to run; with no display the test of the window is
skipped:

```
xvfb-run -a dbus-run-session -- sh -c 'xfwm4 & sleep 2; go test .'
```

On Android `quevu-apk -test` makes an application of them, which writes
what they say in the log of the system. They need no keyboard: what they
press goes in through the window, as from a keyboard on the screen. The
part about dark colors needs Android 12 or later.

## Demo

`go run ./demo` opens a window with a form and the four pickers, in the menu
Ask.
