// demo shows a form and the four pickers. What comes out is written in the
// note of its tab.
package main

import (
	"fmt"
	"log"
	"strings"
	"time"

	dlg "github.com/pablo-botella/quevu-dlg"
	"github.com/pablo-botella/quevu/qui"
)

type config struct {
	URL, User, Password, Method string
	Retries                     int
	Ratio                       float64
	Timeout                     time.Duration
	Cache                       bool
	Database, Export, OutDir    string
	Notes                       string
}

func main() {
	w := qui.NewWindow("quevu-dlg demo")
	cfg := config{
		URL: "https://www.example.com", Method: "GET", Retries: 3, Ratio: 0.5,
		Timeout: 90 * time.Second, Cache: true,
	}

	home := w.OpenControls("Demo")
	home.Add("Forms and pickers").Set(qui.State{Color: qui.Green, Text: "Use the Ask menu"})

	settings := func() {
		note := "Nothing is stored: this is only a demo."
		for {
			if !dlg.Form(w, "Connection",
				dlg.Note(note),
				dlg.Input("Url", &cfg.URL),
				dlg.Input("User", &cfg.User),
				dlg.Password("Password", &cfg.Password),
				dlg.Input("Method", &cfg.Method, "GET", "POST", "PUT"),
				dlg.Input("Retries", &cfg.Retries),
				dlg.Input("Ratio", &cfg.Ratio),
				dlg.Input("Timeout", &cfg.Timeout),
				dlg.Input("Use the cache", &cfg.Cache),
				dlg.File("Database", &cfg.Database, "*.db", "*.sqlite"),
				dlg.SaveFile("Export to", &cfg.Export, "*.csv"),
				dlg.Folder("Output folder", &cfg.OutDir),
				dlg.Memo("Notes", &cfg.Notes, 5),
			).Wait() {
				home.SetNote("Canceled")
				return
			}
			// What makes a good value is for the program to say.
			if cfg.URL != "" {
				break
			}
			note = "The url cannot be empty."
		}
		shown := cfg
		shown.Password = strings.Repeat("*", len(cfg.Password))
		shown.Notes = strings.ReplaceAll(cfg.Notes, "\n", " / ")
		home.SetNote(fmt.Sprintf("%+v", shown))
	}
	say := func(path string, ok bool) {
		if !ok {
			path = "Canceled"
		}
		home.SetNote(path)
	}

	ask := w.Menu("&Ask")
	ask.Add("&Form...", settings)
	ask.Separator()
	ask.Add("&File...", func() { say(dlg.PickFile(w, "Open a text", "*.txt", "*.md").Wait()) })
	ask.Add("Fi&les...", func() {
		paths, ok := dlg.PickFiles(w, "Open some files").Wait()
		say(strings.Join(paths, " | "), ok)
	})
	ask.Add("&Save as...", func() { say(dlg.PickSave(w, "Save the report", "*.csv").Wait()) })
	ask.Add("F&older...", func() { say(dlg.PickFolder(w, "Choose a folder").Wait()) })

	if err := w.Run(); err != nil {
		log.Fatal(err)
	}
}
