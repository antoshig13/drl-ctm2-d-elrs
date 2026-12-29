package main

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"sync/atomic"
	"time"
	"unicode"
	"unicode/utf8"

	"drlapp/disk"
	"drlapp/radio"
	"drlapp/rxflash"
)

// ReceiverState is the receiver's half of the window.
type ReceiverState struct {
	// waiting for a probe, choose a probe, connecting to the chip, ready, locked, working, done or failed
	Step     string              `json:"step"`
	Probes   []rxflash.ProbeInfo `json:"probes"`
	Probe    string              `json:"probe"` // its name
	Firmware rxflash.Firmware    `json:"firmware"`
	Serial   string              `json:"serial"`  // of the chip, as in the names of its backups
	IsNewer  bool                `json:"isNewer"` // than the version to flash
	Latest   string              `json:"latest"`  // the version to flash
	Backups  []string            `json:"backups"` // files that can be put back, the newest first
	Work     string              `json:"work"`    // what is happening, for the user
	Done     int                 `json:"done"`
	Total    int                 `json:"total"`
	Backup   string              `json:"backup"` // where the old firmware was saved
	Folder   string              `json:"folder"`
	Restored bool                `json:"restored"` // or being restored
	Problem  string              `json:"problem"`
}

const maxTroubles = 5

const backupSpace = 2 << 20 // a backup has 512 KB

type command struct{ name, argument string }

type receiverJob struct {
	app      *app
	find     func() ([]rxflash.ProbeInfo, error)
	folder   string // of the backups
	commands chan command

	isOpen   atomic.Bool // the user looks at this half. Until then, no probe is touched
	probe    rxflash.ProbeInfo
	receiver *rxflash.Receiver
	troubles int // failed checks in a row
	state    ReceiverState
}

func newReceiverJob(a *app, find func() ([]rxflash.ProbeInfo, error), folder string) *receiverJob {
	return &receiverJob{app: a, find: find, folder: folder, commands: make(chan command, 8),
		state: ReceiverState{Step: "waiting"}}
}

// backupFolder is in the user's documents, which Windows may keep in OneDrive.
func backupFolder() string {
	home, err := os.UserHomeDir()
	if err != nil {
		home = "."
	}
	for _, documents := range []string{filepath.Join(home, "Documents"), filepath.Join(os.Getenv("OneDrive"), "Documents")} {
		if info, err := os.Stat(documents); err == nil && info.IsDir() && filepath.IsAbs(documents) {
			return filepath.Join(documents, "DRL Receiver Backups")
		}
	}
	return filepath.Join(home, "DRL Receiver Backups")
}

// open says which half of the window the user looks at. It is not one of the commands, because those are lost when many
// come during a long job.
func (job *receiverJob) open(half string) {
	job.isOpen.Store(half == "receiver")
	job.send("")("") // without waiting for the next second
}

// send is for the buttons of the window.
func (job *receiverJob) send(name string) func(argument string) {
	return func(argument string) {
		select {
		case job.commands <- command{name, argument}:
		default: // it is busy, and the button is gone by now
		}
	}
}

func (job *receiverJob) watch() {
	for {
		var next command
		select {
		case next = <-job.commands:
		case <-time.After(time.Second):
		}
		job.handle(next)
	}
}

func (job *receiverJob) handle(next command) {
	step := job.state.Step
	switch {
	case !job.isOpen.Load() && (step == "choose" || step == "connecting" || step == "ready" || step == "locked"):
		job.disconnect(ReceiverState{Step: "waiting"})
	case next.name == "again" && (step == "done" || step == "failed"):
		job.disconnect(ReceiverState{Step: "waiting"})
	case next.name == "choose" && step == "choose":
		for _, probe := range job.state.Probes {
			if probe.ID == next.argument && probe.Problem == "" {
				job.connect(probe)
			}
		}
	case next.name == "flash" && step == "ready":
		// The user has answered the question about an unknown firmware when the window sends "unknown".
		if job.state.Firmware.Kind != rxflash.FirmwareUnknown || next.argument == rxflash.FirmwareUnknown {
			job.work(func(image *rxflash.Image) error {
				return job.receiver.Flash(image, next.argument == rxflash.FirmwareUnknown, job.progress)
			}, false)
		}
	case next.name == "restore" && step == "ready":
		for _, name := range job.state.Backups {
			if name == next.argument { // only a file from the list
				job.work(func(*rxflash.Image) error {
					return job.receiver.Restore(filepath.Join(job.folder, name), job.progress)
				}, true)
				break
			}
		}
	case next.name == "erase" && step == "locked" && next.argument == rxflash.EraseConfirmation:
		job.erase()
	case job.isOpen.Load():
		job.look()
	}
}

func (job *receiverJob) show(state ReceiverState) {
	state.Latest, state.Folder = job.app.image().Version, job.folder
	job.state = state
	job.app.change(func(all *State) { all.Receiver = state })
}

func (job *receiverJob) disconnect(next ReceiverState) {
	if job.receiver != nil {
		job.receiver.Close()
		job.receiver = nil
	}
	job.show(next)
}

func (job *receiverJob) fail(err error) {
	job.disconnect(ReceiverState{Step: "failed", Problem: sentence(err), Backup: job.state.Backup})
}

// look follows what is plugged in, until the user presses a button.
func (job *receiverJob) look() {
	switch job.state.Step {
	case "waiting", "choose":
		probes, err := job.find()
		if err != nil {
			job.fail(err)
			return
		}
		switch {
		case len(probes) == 0:
			job.show(ReceiverState{Step: "waiting"})
		case len(probes) == 1 && probes[0].Problem == "":
			job.connect(probes[0])
		default:
			job.show(ReceiverState{Step: "choose", Probes: probes})
		}
	case "connecting", "ready", "locked":
		job.check()
	}
}

func (job *receiverJob) connect(probe rxflash.ProbeInfo) {
	receiver, err := rxflash.Open(probe)
	if err != nil {
		job.fail(err)
		return
	}
	job.probe, job.receiver = probe, receiver
	job.check()
}

// check runs every second, to notice the battery and pulled wires.
func (job *receiverJob) check() {
	if job.state.Step == "ready" && job.receiver.IsStillThere() {
		return
	}
	report, err := job.receiver.Check()
	if err == nil || errors.Is(err, rxflash.ErrLocked) || errors.Is(err, rxflash.ErrNoChip) {
		job.troubles = 0
	} else {
		job.troubles++
	}
	switch {
	case err == nil:
		job.show(ReceiverState{Step: "ready", Probe: job.probe.Name, Firmware: report.Firmware, Backups: job.backups(),
			Serial: report.ChipSerial[len(report.ChipSerial)-8:], IsNewer: radio.IsNewer(report.Firmware.Version, job.app.image().Version)})
	case errors.Is(err, rxflash.ErrLocked):
		job.show(ReceiverState{Step: "locked", Probe: job.probe.Name, Firmware: report.Firmware})
	case errors.Is(err, rxflash.ErrNoChip):
		if job.isUnplugged() {
			job.disconnect(ReceiverState{Step: "waiting"})
			return
		}
		job.show(ReceiverState{Step: "connecting", Probe: job.probe.Name})
	case job.isUnplugged():
		job.disconnect(ReceiverState{Step: "waiting"})
	case job.troubles < maxTroubles && !errors.Is(err, rxflash.ErrWrongChip): // somebody is still connecting the wires
		job.show(ReceiverState{Step: "connecting", Probe: job.probe.Name})
	default:
		job.troubles = 0
		job.fail(err)
	}
}

func (job *receiverJob) isUnplugged() bool {
	probes, err := job.find()
	for _, probe := range probes {
		if probe.ID == job.probe.ID {
			return false
		}
	}
	return err == nil
}

// Backups of empty or broken receivers are saved too, but there is nothing in them to put back.
var usefulBackup = regexp.MustCompile(`^rx-[^-]+-(drl|reborn)-.*\.bin$`)

func (job *receiverJob) backups() []string {
	names := []string{}
	files, _ := os.ReadDir(job.folder)
	for _, file := range files {
		if usefulBackup.MatchString(file.Name()) {
			names = append(names, file.Name())
		}
	}
	age := func(name string) time.Time {
		info, err := os.Stat(filepath.Join(job.folder, name))
		if err != nil {
			return time.Time{}
		}
		return info.ModTime()
	}
	sort.SliceStable(names, func(a, b int) bool { return age(names[a]).After(age(names[b])) })
	return names
}

func (job *receiverJob) progress(step string, done, total int) {
	state := job.state
	percentBefore, percent := -1, -1
	if state.Total > 0 {
		percentBefore = 100 * state.Done / state.Total
	}
	if total > 0 {
		percent = 100 * done / total
	}
	if state.Step == "working" && state.Work == step && percent == percentBefore {
		return // it is called often
	}
	state.Step, state.Work, state.Done, state.Total = "working", step, done, total
	job.show(state)
}

// work backs up, and then writes. Nothing is written without a backup.
func (job *receiverJob) work(write func(image *rxflash.Image) error, isRestore bool) {
	job.state.Restored = isRestore
	job.app.work(func() {
		if err := disk.Check(job.folder, backupSpace); err != nil {
			job.fail(fmt.Errorf("there is not enough space on this computer for the backup: %w. Nothing was changed", err))
			return
		}
		backup, err := job.receiver.Backup(job.folder, job.progress)
		if err != nil {
			job.fail(err)
			return
		}
		job.state.Backup = backup.Path
		job.write(write, isRestore)
	})
}

func (job *receiverJob) write(write func(image *rxflash.Image) error, isRestore bool) {
	if err := write(job.app.image()); err != nil {
		job.fail(err)
		return
	}
	job.disconnect(ReceiverState{Step: "done", Backup: job.state.Backup, Restored: isRestore})
}

func (job *receiverJob) erase() {
	job.app.work(func() {
		if err := job.receiver.EraseLocked(rxflash.EraseConfirmation, job.progress); err != nil {
			job.fail(err)
			return
		}
		job.write(func(image *rxflash.Image) error { return job.receiver.Flash(image, true, job.progress) }, false)
	})
}

// sentence makes an error ready for the window.
func sentence(err error) string {
	text := err.Error()
	first, size := utf8.DecodeRuneInString(text)
	return string(unicode.ToUpper(first)) + text[size:] + "."
}
