package rxflash

import (
	"bytes"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

const currentVersion = "1.4.0"

func releasedHex(t *testing.T) []byte {
	t.Helper()
	files, _ := filepath.Glob("../../../firmware/elrs-rx-mk22-v*.hex")
	if len(files) == 0 {
		t.Fatal("no firmware in the project")
	}
	content, err := os.ReadFile(files[len(files)-1])
	if err != nil {
		t.Fatal(err)
	}
	return content
}

func releasedImage(t *testing.T) *Image {
	t.Helper()
	image, err := ParseHex(releasedHex(t))
	if err != nil {
		t.Fatal(err)
	}
	return image
}

func open(t *testing.T, kind string, chip *fakeChip) *Receiver {
	t.Helper()
	receiver, err := Open(simulatedProbe(kind, chip))
	if err != nil {
		t.Fatal(err)
	}
	return receiver
}

func must(t *testing.T, err error) {
	t.Helper()
	if err != nil {
		t.Fatal(err)
	}
}

func mustFail(t *testing.T, err error, part string) {
	t.Helper()
	if err == nil || !strings.Contains(err.Error(), part) {
		t.Fatalf("expected an error with %q, got %v", part, err)
	}
}

func checkFlashed(t *testing.T, chip *fakeChip, image *Image) {
	t.Helper()
	for _, address := range image.sectors {
		if !bytes.Equal(chip.flash[address:address+sectorSize], image.content[address:address+sectorSize]) {
			t.Fatalf("the flash is different at 0x%X", address)
		}
	}
	if chip.isHalted || chip.catch != 0 || chip.isLocked {
		t.Fatal("the new firmware does not run")
	}
}

func TestBackupFlashAndRestoreWithEveryProbe(t *testing.T) {
	for _, kind := range []string{KindCmsisDap, KindStLink} {
		t.Run(kind, func(t *testing.T) {
			chip, folder := newFakeChip(SimulatedDRL), t.TempDir()
			original := bytes.Clone(chip.flash)
			receiver := open(t, kind, chip)
			report, err := receiver.Check()
			must(t, err)
			if report.Firmware.Kind != FirmwareDRL || len(report.ChipSerial) != 24 {
				t.Fatalf("wrong report %+v", report)
			}
			image := releasedImage(t)
			mustFail(t, receiver.Flash(image, false, nil), "backed up first")

			last := map[string]int{}
			progress := func(step string, done, total int) {
				if done < last[step] || done > total {
					t.Fatalf("progress runs backwards in %q", step)
				}
				last[step] = done
			}
			backup, err := receiver.Backup(folder, progress)
			must(t, err)
			saved, err := os.ReadFile(backup.Path)
			must(t, err)
			if !bytes.Equal(saved, original) || !bytes.Equal(chip.flash, original) {
				t.Fatal("the backup is different, or the chip was changed")
			}
			must(t, receiver.Flash(image, false, progress))
			checkFlashed(t, chip, image)
			if len(last) != 5 {
				t.Fatalf("some steps are missing: %v", last)
			}
			if !bytes.Equal(chip.flash[applicationEnd:], original[applicationEnd:]) {
				t.Fatal("settings were changed")
			}
			must(t, receiver.Close())

			receiver = open(t, kind, chip)
			report, err = receiver.Check()
			must(t, err)
			if report.Firmware.Kind != FirmwareReborn || report.Firmware.Version != currentVersion {
				t.Fatalf("wrong report %+v", report)
			}
			_, err = receiver.Backup(folder, nil)
			must(t, err)
			must(t, receiver.Restore(backup.Path, nil))
			if !bytes.Equal(chip.flash, original) {
				t.Fatal("the restored firmware is different")
			}
			must(t, receiver.Close())
		})
	}
}

func TestLargePackets(t *testing.T) {
	chip := newFakeChip(SimulatedDRL)
	probe := simulatedProbe(KindCmsisDap, chip)
	probe.open = func() (usbPort, error) { return &fakeCmsisDap{chip: chip, isBulk: true}, nil }
	receiver, err := Open(probe)
	must(t, err)
	_, err = receiver.Check()
	must(t, err)
	_, err = receiver.Backup(t.TempDir(), nil)
	must(t, err)
	must(t, receiver.Flash(releasedImage(t), false, nil))
	checkFlashed(t, chip, releasedImage(t))
}

func TestSameFirmwareAgainChangesNothing(t *testing.T) {
	chip, folder := newFakeChip(SimulatedDRL), t.TempDir()
	for range 2 {
		receiver := open(t, KindCmsisDap, chip)
		_, err := receiver.Check()
		must(t, err)
		chip.commands = 0
		_, err = receiver.Backup(folder, nil)
		must(t, err)
		must(t, receiver.Flash(releasedImage(t), false, nil))
		must(t, receiver.Close())
	}
	if chip.commands != 0 {
		t.Fatalf("%d flash commands for the same firmware", chip.commands)
	}
}

func TestSameBackupIsSavedOnce(t *testing.T) {
	chip, folder := newFakeChip(SimulatedDRL), t.TempDir()
	receiver := open(t, KindCmsisDap, chip)
	_, err := receiver.Check()
	must(t, err)
	first, err := receiver.Backup(folder, nil)
	must(t, err)
	second, err := receiver.Backup(folder, nil)
	must(t, err)
	if first.Existed || !second.Existed || first.Path != second.Path {
		t.Fatalf("%+v %+v", first, second)
	}
	must(t, receiver.Close())
	if chip.isHalted {
		t.Fatal("the receiver still stands still")
	}
}

func flashWith(t *testing.T, chip *fakeChip, folder string) error {
	receiver := open(t, KindCmsisDap, chip)
	defer receiver.Close()
	_, err := receiver.Check()
	must(t, err)
	_, err = receiver.Backup(folder, nil)
	must(t, err)
	return receiver.Flash(releasedImage(t), false, nil)
}

// The power goes away after different numbers of flash commands, above all around the dangerous ones.
func TestPowerLossCanBeRepaired(t *testing.T) {
	image := releasedImage(t)
	folder := t.TempDir()
	kinds, wasLocked := map[string]bool{}, false
	trial := newFakeChip(SimulatedDRL)
	must(t, flashWith(t, trial, folder))
	start, total := trial.startErasedAt, trial.commands
	moments := []int{0, 1, 2, start - 1, start, start + 1, start + 2, start + 3, start + 4, start + 100, total - 7, total - 6, total - 5, total - 2, total - 1}
	for i := 1; i < 20; i++ {
		moments = append(moments, total*i/20)
	}
	for _, commands := range moments {
		chip := newFakeChip(SimulatedDRL)
		chip.flashCommandsUntilPowerLoss = commands
		mustFail(t, flashWith(t, chip, folder), "flash again")
		chip.returnPower()
		receiver := open(t, KindCmsisDap, chip)
		report, err := receiver.Check()
		if report.Firmware.Kind == FirmwareReborn {
			t.Fatalf("%d commands: an unfinished flash looks finished", commands)
		}
		kinds[report.Firmware.Kind] = true
		wasLocked = wasLocked || report.Locked
		if errors.Is(err, ErrLocked) {
			must(t, receiver.EraseLocked(EraseConfirmation, nil))
		} else {
			must(t, err)
			_, err = receiver.Backup(folder, nil)
			must(t, err)
		}
		must(t, receiver.Flash(image, false, nil))
		checkFlashed(t, chip, image)
	}
	if !wasLocked || !kinds[FirmwareBroken] || !kinds[FirmwareDRL] {
		t.Fatalf("not every case was tested: %v", kinds)
	}
}

func TestCrashingChipIsCaught(t *testing.T) {
	for _, kind := range []string{KindCmsisDap, KindStLink} {
		chip := newFakeChip(SimulatedDRL)
		chip.flash = bytes.Repeat([]byte{0xFF}, flashSize)
		chip.flash[configStart+12] = 0xFE
		chip.reset()
		receiver := open(t, kind, chip)
		report, err := receiver.Check()
		must(t, err)
		if report.Firmware.Kind != FirmwareEmpty || !receiver.IsStillThere() {
			t.Fatalf("%+v", report)
		}
		_, err = receiver.Backup(t.TempDir(), nil)
		must(t, err)
		must(t, receiver.Flash(releasedImage(t), false, nil))
		checkFlashed(t, chip, releasedImage(t))
		chip.isGone = true
		if receiver.IsStillThere() {
			t.Fatal("the missing power was not noticed")
		}
	}
}

func TestLockedChip(t *testing.T) {
	for _, kind := range []string{KindCmsisDap, KindStLink} {
		chip := newFakeChip(SimulatedLocked)
		before := bytes.Clone(chip.flash)
		receiver := open(t, kind, chip)
		report, err := receiver.Check()
		if !errors.Is(err, ErrLocked) || !report.Locked {
			t.Fatalf("%+v %v", report, err)
		}
		_, err = receiver.Backup(t.TempDir(), nil)
		mustFail(t, err, "checked first")
		mustFail(t, receiver.Flash(releasedImage(t), true, nil), "backed up first")
		mustFail(t, receiver.EraseLocked("yes", nil), "not confirmed")
		if !bytes.Equal(chip.flash, before) {
			t.Fatal("the locked chip was changed without a confirmation")
		}
		must(t, receiver.EraseLocked(EraseConfirmation, nil))
		must(t, receiver.Flash(releasedImage(t), false, nil))
		checkFlashed(t, chip, releasedImage(t))
	}
}

func TestEraseLockedRefusesAnOpenChip(t *testing.T) {
	chip := newFakeChip(SimulatedDRL)
	before := bytes.Clone(chip.flash)
	receiver := open(t, KindCmsisDap, chip)
	mustFail(t, receiver.EraseLocked(EraseConfirmation, nil), "not locked")
	if !bytes.Equal(chip.flash, before) {
		t.Fatal("the chip was erased")
	}
}

func TestTrouble(t *testing.T) {
	for _, kind := range []string{KindCmsisDap, KindStLink} {
		_, err := open(t, kind, newFakeChip(SimulatedNoChip)).Check()
		if !errors.Is(err, ErrNoChip) {
			t.Fatal(err)
		}

		chip := newFakeChip(SimulatedUnknown)
		receiver := open(t, kind, chip)
		report, err := receiver.Check()
		must(t, err)
		if report.Firmware.Kind != FirmwareUnknown {
			t.Fatalf("%+v", report)
		}
		_, err = receiver.Backup(t.TempDir(), nil)
		must(t, err)
		mustFail(t, receiver.Flash(releasedImage(t), false, nil), "really a CTM2-D")
		if chip.commands != 0 {
			t.Fatal("the unknown firmware was changed")
		}
		must(t, receiver.Flash(releasedImage(t), true, nil))

		chip = newFakeChip(SimulatedDRL)
		receiver = open(t, kind, chip)
		_, err = receiver.Check()
		must(t, err)
		chip.damagedReads = 1
		_, err = receiver.Backup(t.TempDir(), nil)
		mustFail(t, err, "differently the second time")
		mustFail(t, receiver.Flash(releasedImage(t), false, nil), "backed up first")

		chip.protection = 0xFFFFFFFE
		_, err = receiver.Backup(t.TempDir(), nil)
		must(t, err)
		mustFail(t, receiver.Flash(releasedImage(t), false, nil), "write protected")
		if chip.commands != 0 {
			t.Fatal("the protected chip was changed")
		}
	}
}

func TestParseHexRefuses(t *testing.T) {
	good := string(releasedHex(t))
	lines := strings.SplitAfter(good, "\n")
	for name, bad := range map[string]string{
		"a cut file":     strings.Join(lines[:len(lines)/2], ""),
		"a missing line": strings.Join(append(append([]string{}, lines[:1500]...), lines[1501:]...), ""),
		"a changed line": strings.Replace(good, lines[10], strings.Replace(lines[10], lines[10][9:11], "5A", 1), 1),
		"other text":     "not a hex file",
		"nothing":        "",
	} {
		if _, err := ParseHex([]byte(bad)); err == nil {
			t.Errorf("%s was accepted", name)
		}
	}
	image := releasedImage(t)
	for name, change := range map[string]func(){
		"a lock":            func() { image.content[configStart+12] = 0xFF },
		"disabled erase":    func() { image.content[configStart+12] = 0xEE },
		"protection":        func() { image.content[configStart+8] = 0x00 },
		"another product":   func() { image.content[bootSize+infoOffset+4]++ },
		"a wrong start":     func() { image.content[7] = 0x20 },
		"data past its end": func() { image.content[applicationEnd-1] = 0 },
	} {
		image = releasedImage(t)
		change()
		if image.check() == nil {
			t.Errorf("%s was accepted", name)
		}
	}
}

func TestRestoreRefusesOtherFiles(t *testing.T) {
	good := newFakeChip(SimulatedDRL).flash
	if _, err := parseBackup(good); err != nil {
		t.Fatal(err)
	}
	locked := bytes.Clone(good)
	locked[configStart+12] = 0xFF
	for _, bad := range [][]byte{good[:1000], newFakeChip(SimulatedUnknown).flash, locked} {
		if _, err := parseBackup(bad); err == nil {
			t.Error("a wrong backup was accepted")
		}
	}
}

// With RX_DUMP and OTHER_DUMP, real firmware that cannot be in the repository is recognized too.
func TestRealDumps(t *testing.T) {
	for variable, kind := range map[string]string{"RX_DUMP": FirmwareDRL, "OTHER_DUMP": FirmwareUnknown} {
		if path := os.Getenv(variable); path != "" {
			content, err := os.ReadFile(path)
			must(t, err)
			if found := recognize(content); found.Kind != kind {
				t.Errorf("%s is %+v", variable, found)
			}
		}
	}
}
