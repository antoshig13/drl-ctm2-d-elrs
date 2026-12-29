package main

import (
	"os"
	"path/filepath"
	"testing"

	"drlapp/disk"
	"drlapp/rxflash"
)

type receiverTest struct {
	*testing.T
	job    *receiverJob
	probes []rxflash.ProbeInfo
}

func newReceiverTest(t *testing.T, receiver string) *receiverTest {
	image, err := rxflash.ParseHex(builtInFirmware)
	if err != nil {
		t.Fatal(err)
	}
	test := &receiverTest{T: t, probes: []rxflash.ProbeInfo{rxflash.Simulated(rxflash.KindStLink, receiver, false)}}
	a := &app{firmware: image, watchers: map[chan struct{}]bool{}}
	test.job = newReceiverJob(a, func() ([]rxflash.ProbeInfo, error) { return test.probes, nil }, t.TempDir())
	return test
}

// do presses a button, or lets a second pass, and expects a step.
func (test *receiverTest) do(name, argument, step string) ReceiverState {
	test.Helper()
	if name == "open" {
		test.job.isOpen.Store(argument == "receiver")
		if step == "waiting" && argument == "receiver" {
			return test.job.state // the next second connects
		}
	}
	test.job.handle(command{name, argument})
	if test.job.state.Step != step {
		test.Fatalf("%q instead of %q after %q: %+v", test.job.state.Step, step, name, test.job.state)
	}
	return test.job.state
}

func (test *receiverTest) backups() int {
	files, _ := filepath.Glob(filepath.Join(test.job.folder, "*.bin"))
	return len(files)
}

func TestFlashAndRestore(t *testing.T) {
	test := newReceiverTest(t, rxflash.SimulatedDRL)
	test.do("", "", "waiting") // the probe is not touched before the user opens this half
	if state := test.do("open", "receiver", "waiting"); state.Probe != "" {
		t.Error(state)
	}
	if state := test.do("", "", "ready"); state.Firmware.Kind != rxflash.FirmwareDRL {
		t.Error(state)
	}
	test.do("restore", "../secret.bin", "ready")
	done := test.do("flash", "", "done")
	if _, err := os.Stat(done.Backup); err != nil || test.backups() != 1 {
		t.Error("no backup:", err)
	}
	test.do("", "", "done")
	test.do("again", "", "waiting")
	state := test.do("", "", "ready")
	if state.Firmware.Version != state.Latest || len(state.Backups) != 1 {
		t.Error(state)
	}
	if !test.do("restore", state.Backups[0], "done").Restored {
		t.Error("not restored")
	}
	test.do("again", "", "waiting")
	if state := test.do("", "", "ready"); state.Firmware.Kind != rxflash.FirmwareDRL || len(state.Backups) != 2 {
		t.Error(state)
	}
}

func TestNoSpaceForTheBackup(t *testing.T) {
	test := newReceiverTest(t, rxflash.SimulatedDRL)
	test.do("open", "receiver", "waiting")
	test.do("", "", "ready")
	stop := disk.Pretend(1000)
	defer stop()
	test.do("flash", "", "failed")
	stop()
	test.do("again", "", "waiting")
	if state := test.do("", "", "ready"); state.Firmware.Kind != rxflash.FirmwareDRL {
		t.Error("the receiver was changed:", state)
	}
}

func TestUnknownFirmwareNeedsAnAnswer(t *testing.T) {
	test := newReceiverTest(t, rxflash.SimulatedUnknown)
	test.do("open", "receiver", "waiting")
	test.do("", "", "ready")
	test.do("flash", "", "ready")
	if test.backups() != 0 {
		t.Error("it started without the answer")
	}
	test.do("flash", rxflash.FirmwareUnknown, "done")
}

func TestManyClicksDuringAJob(t *testing.T) {
	test := newReceiverTest(t, rxflash.SimulatedDRL)
	for range 50 {
		test.job.open("receiver")
		test.job.open("radio")
	}
	test.job.open("receiver")
	if !test.job.isOpen.Load() {
		t.Error("the last click was lost")
	}
}

func TestWhatCanBePutBack(t *testing.T) {
	test := newReceiverTest(t, rxflash.SimulatedDRL)
	for _, name := range []string{"rx-1234ABCD-drl-2026-01-01-101010.bin", "rx-1234ABCD-reborn-9.0.0-2026-01-01-101010.bin",
		"rx-1234ABCD-empty-2026-01-01-101010.bin", "rx-1234ABCD-broken-2026-01-01-101010.bin", "other.bin"} {
		os.WriteFile(filepath.Join(test.job.folder, name), nil, 0o644)
	}
	test.do("open", "receiver", "waiting")
	if state := test.do("", "", "ready"); len(state.Backups) != 2 || len(state.Serial) != 8 || state.IsNewer {
		t.Error(state)
	}
}

func TestLockedChipNeedsAnAnswer(t *testing.T) {
	test := newReceiverTest(t, rxflash.SimulatedLocked)
	test.do("open", "receiver", "waiting")
	test.do("", "", "locked")
	test.do("flash", "", "locked")
	test.do("erase", "", "locked")
	test.do("erase", rxflash.EraseConfirmation, "done")
}

func TestProbesComeAndGo(t *testing.T) {
	test := newReceiverTest(t, rxflash.SimulatedNoChip)
	probe := test.probes[0]
	test.probes = nil
	test.do("open", "receiver", "waiting")
	test.do("", "", "waiting")
	test.probes = []rxflash.ProbeInfo{probe}
	test.do("", "", "connecting")
	test.probes = nil
	test.do("", "", "waiting")
	test.probes = []rxflash.ProbeInfo{probe, {ID: "x", Name: "ST-Link", Problem: "no driver"}}
	test.do("", "", "choose")
	test.do("choose", "x", "choose")
	test.do("choose", probe.ID, "connecting")
	test.do("open", "radio", "waiting")
	test.do("", "", "waiting")
}
