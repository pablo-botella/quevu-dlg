---
mkskill:
  pos: 5
  in: ai*
---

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

- Never call `Wait` on the goroutine that has to call `Run` before it
  does: the window would never open and the answer would never come.
- There is no validation by callback and no layout to set: both are left
  out on purpose. See below for what to do instead.
