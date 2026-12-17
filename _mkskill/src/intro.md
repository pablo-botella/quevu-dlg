---
mkskill:
  pos: 10
  in: readme
---

# quevu-dlg

Asks the user for a few things in a
[quevu](https://github.com/pablo-botella/quevu) window: a form in a tab of
its own, and the file and folder pickers of the system.

```go
f := dlg.Form(w, "Connection",
	dlg.Input("Url", &cfg.URL),
	dlg.Input("Retries", &cfg.Retries),
	dlg.Input("Method", &cfg.Method, "GET", "POST"),
	dlg.Input("Use cache", &cfg.Cache),
	dlg.File("Database", &cfg.Path, "*.db", "*.sqlite"),
	dlg.Folder("Output", &cfg.OutDir),
)
if f.Wait() {
	start(cfg)
}
```

A form is a list of variables. The type of each one decides how it is
asked for, the form lays itself out, and with OK the variables have what
the user typed. It is not a toolkit to build interfaces with: it is what
gets a program out of trouble when it has to ask for something.
