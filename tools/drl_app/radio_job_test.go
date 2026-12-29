package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"drlapp/radio"
)

// Radios come and go, as folders.
func TestRadiosAreInstalledOnce(t *testing.T) {
	folder, away := t.TempDir(), t.TempDir()
	connect := func(name, board string) {
		os.MkdirAll(filepath.Join(away, name, "RADIO"), 0o755)
		os.MkdirAll(filepath.Join(away, name, "MODELS"), 0o755)
		os.WriteFile(filepath.Join(away, name, "RADIO", "radio.yml"), []byte("board: "+board+"\nsemver: 2.11.0\n"), 0o644)
		os.Rename(filepath.Join(away, name), filepath.Join(folder, name))
	}
	disconnect := func(name string) { os.Rename(filepath.Join(folder, name), filepath.Join(away, name)) }

	pack, err := radio.OpenPackage(builtInZip, builtInVersion)
	if err != nil {
		t.Fatal(err)
	}
	a := &app{pack: pack, watchers: map[chan struct{}]bool{}}
	job := newRadioJob(a, folder)
	check := func(chosen, step string) RadioState {
		t.Helper()
		job.look(chosen)
		if a.state.Radio.Step != step {
			t.Fatalf("%q instead of %q: %+v", a.state.Radio.Step, step, a.state.Radio)
		}
		return a.state.Radio
	}
	check("", "waiting")
	connect("one", "tx16s")
	check("", "found") // the receiver comes first
	job.isOpen.Store(true)
	if first := check("", "done"); first.Before != "" || len(first.Report.Written) == 0 {
		t.Error(first)
	}
	disconnect("one")
	check("", "done") // it was ejected
	connect("one", "tx16s")
	if again := check("", "done"); len(again.Report.Written) == 0 {
		t.Error("the report is gone although the drive only came back")
	}
	disconnect("one")
	connect("small", "boxer")
	check("", "failed")
	disconnect("small")
	check("", "waiting")

	connect("pulled", "tx16s")
	pulled := job.cards()[0]
	disconnect("pulled")
	os.WriteFile(filepath.Join(folder, "pulled"), nil, 0o644) // so that nothing can be written there
	job.install(pulled, false)
	if state := check("", "failed"); !state.IsGone || !strings.Contains(state.Problem, "unplugged") {
		t.Error(state)
	}
	check("", "failed") // until a radio is connected again
	os.Remove(filepath.Join(folder, "pulled"))

	connect("two", "tx15")
	connect("three", "tx16s")
	if len(check("", "choose").Choices) != 2 {
		t.Error(a.state.Radio)
	}
	if check(filepath.Join(folder, "two"), "done").Name != "TX15" {
		t.Error(a.state.Radio)
	}
	if _, err := os.Stat(filepath.Join(folder, "three", "SCRIPTS")); err == nil {
		t.Error("the other radio was changed too")
	}
}
