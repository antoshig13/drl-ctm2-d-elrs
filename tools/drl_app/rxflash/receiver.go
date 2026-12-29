package rxflash

import (
	"bytes"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"time"
)

// Steps that Progress reports.
const (
	StepRead         = "Reading the old firmware"
	StepReadAgain    = "Checking the backup"
	StepCompare      = "Comparing"
	StepWrite        = "Flashing"
	StepVerify       = "Checking the new firmware"
	StepHoldReset    = "Erasing. No wire on nReset? Connect the pad nReset to GND now"
	StepReleaseReset = "Erased. If you connected nReset to GND, remove that wire now"
)

// EraseConfirmation has to be given to EraseLocked, so that nobody calls it by accident.
const EraseConfirmation = "ERASE THE LOCKED CHIP"

const readPiece = 0x1000

// Progress is called often, from the goroutine that called the method.
type Progress func(step string, done, total int)

func (progress Progress) say(step string, done, total int) {
	if progress != nil {
		progress(step, done, total)
	}
}

// Report is what Check found.
type Report struct {
	ChipSerial string   `json:"chipSerial"`
	Locked     bool     `json:"locked"`
	Firmware   Firmware `json:"firmware"`
}

// BackupInfo describes a finished backup.
type BackupInfo struct {
	Path     string   `json:"path"`
	Firmware Firmware `json:"firmware"`
	Existed  bool     `json:"existed"` // the same content was saved before, so there is no new file
}

// Receiver is a receiver on a probe. Its methods must not run at the same time.
type Receiver struct {
	chip     chip
	serial   string
	saved    *BackupInfo
	isErased bool // by EraseLocked. The chip must not restart until it has a firmware
}

// Open connects to a probe. Check comes next.
func Open(probe ProbeInfo) (*Receiver, error) {
	link, err := probe.connect()
	if err != nil {
		return nil, err
	}
	return &Receiver{chip: chip{link: link}}, nil
}

// Close lets the receiver run again, and frees the probe.
func (r *Receiver) Close() error {
	if r.chip.isHalted && !r.isErased {
		_ = r.chip.resume()
	}
	return r.chip.link.close()
}

// Check connects to the chip and looks at it without changing anything. It can be repeated until
// the battery is plugged in: that error is ErrNoChip. For a locked chip, the report comes with ErrLocked.
func (r *Receiver) Check() (Report, error) {
	r.saved, r.isErased, r.serial = nil, false, ""
	if err := r.chip.connect(); err != nil {
		return Report{}, err
	}
	isLocked, err := r.chip.isLocked()
	if err != nil {
		return Report{}, err
	}
	if isLocked {
		return Report{Locked: true, Firmware: Firmware{Kind: FirmwareUnknown, Name: "Locked, cannot be read"}}, ErrLocked
	}
	report, err := r.look()
	if err != nil && !errors.Is(err, ErrWrongChip) {
		if r.chip.stopCrashing() == nil {
			report, err = r.look()
		}
	}
	return report, err
}

func (r *Receiver) look() (Report, error) {
	var err error
	if r.serial, err = r.chip.identify(); err != nil {
		return Report{}, err
	}
	firmware, err := r.recognizeQuickly()
	return Report{ChipSerial: r.serial, Firmware: firmware}, err
}

// IsStillThere is a quick look at whether the receiver of the last Check is still connected.
// It can be called every second, unlike Check, which reads a part of the flash.
func (r *Receiver) IsStillThere() bool {
	if r.serial == "" {
		return false
	}
	serial, err := r.chip.identify()
	return err == nil && serial == r.serial
}

// recognizeQuickly reads only as much of the flash as it needs.
func (r *Receiver) recognizeQuickly() (Firmware, error) {
	flash := bytes.Repeat([]byte{0xFF}, flashSize)
	pieces := [][2]uint32{
		{0, bootSize + infoOffset + infoSize},
		{drlTextStart, drlTextEnd},
		{bootSize, drlTextStart},
		{drlTextEnd, applicationEnd},
	}
	for i, piece := range pieces {
		if err := r.chip.link.readWords(piece[0], flash[piece[0]:piece[1]]); err != nil {
			return Firmware{}, err
		}
		// An empty beginning could still be followed by something.
		firmware := recognize(flash)
		if firmware.Kind == FirmwareReborn || firmware.Kind == FirmwareDRL || i == len(pieces)-1 {
			return firmware, nil
		}
	}
	return Firmware{}, nil
}

func (r *Receiver) readAll(progress Progress, step string, content []byte) error {
	for done := 0; done < len(content); done += readPiece {
		progress.say(step, done, len(content))
		if err := r.chip.link.readWords(uint32(done), content[done:min(done+readPiece, len(content))]); err != nil {
			return err
		}
	}
	progress.say(step, len(content), len(content))
	return nil
}

// Backup reads the whole flash twice, compares, and saves it in the folder. It never replaces a file.
// The receiver stands still from now on, until Flash or Close.
func (r *Receiver) Backup(folder string, progress Progress) (BackupInfo, error) {
	if r.serial == "" {
		return BackupInfo{}, errors.New("the receiver has to be checked first")
	}
	if err := r.chip.halt(); err != nil {
		return BackupInfo{}, err
	}
	first, second := make([]byte, flashSize), make([]byte, flashSize)
	if err := r.readAll(progress, StepRead, first); err != nil {
		return BackupInfo{}, fmt.Errorf("the backup failed, and nothing was changed: %w", err)
	}
	if err := r.readAll(progress, StepReadAgain, second); err != nil {
		return BackupInfo{}, fmt.Errorf("the backup failed, and nothing was changed: %w", err)
	}
	if !bytes.Equal(first, second) {
		return BackupInfo{}, errors.New("the old firmware was read differently the second time, and nothing was changed. Use shorter wires, then try again")
	}
	info := BackupInfo{Firmware: recognize(first)}
	var err error
	if info.Path, info.Existed, err = save(folder, r.fileName(info.Firmware), first); err != nil {
		return BackupInfo{}, fmt.Errorf("the backup could not be saved, and nothing was changed: %w", err)
	}
	r.saved = &info
	return info, nil
}

func (r *Receiver) fileName(firmware Firmware) string {
	name := "rx-" + r.serial[len(r.serial)-8:] + "-" + firmware.Kind
	if firmware.Version != "" {
		name += "-" + firmware.Version
	}
	return name
}

// save writes a new file and reads it back. If the folder has the same content under
// a name with the same beginning, it returns that file.
func save(folder string, name string, content []byte) (path string, existed bool, err error) {
	if err := os.MkdirAll(folder, 0o755); err != nil {
		return "", false, err
	}
	older, _ := filepath.Glob(filepath.Join(folder, name+"-*.bin"))
	for _, path := range older {
		if saved, err := os.ReadFile(path); err == nil && bytes.Equal(saved, content) {
			return path, true, nil
		}
	}
	start := filepath.Join(folder, name+"-"+time.Now().Format("2006-01-02-150405"))
	path = start + ".bin"
	file, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o644)
	for number := 2; errors.Is(err, os.ErrExist); number++ {
		path = fmt.Sprintf("%s-%d.bin", start, number)
		file, err = os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o644)
	}
	if err != nil {
		return "", false, err
	}
	_, err = file.Write(content)
	err = errors.Join(err, file.Sync(), file.Close())
	if err != nil {
		return "", false, err
	}
	saved, err := os.ReadFile(path)
	if err == nil && !bytes.Equal(saved, content) {
		err = errors.New("the file on the disk is damaged")
	}
	return path, false, err
}

// Flash writes the firmware and checks it, then starts it. It needs a Backup or EraseLocked before.
// Firmware that is neither DRL's nor Reborn is only replaced with allowUnknown, after asking the user.
// Settings and binding of an earlier Reborn stay.
func (r *Receiver) Flash(image *Image, allowUnknown bool, progress Progress) error {
	if r.saved != nil && r.saved.Firmware.Kind == FirmwareUnknown && !allowUnknown {
		return errors.New("the old firmware looks like neither DRL's nor Reborn. Is this really a CTM2-D receiver?")
	}
	return r.write(image, progress)
}

// Restore puts a file from Backup back, with everything in it. It needs a Backup or EraseLocked before.
func (r *Receiver) Restore(path string, progress Progress) error {
	content, err := os.ReadFile(path)
	if err != nil {
		return err
	}
	image, err := parseBackup(content)
	if err != nil {
		return err
	}
	return r.write(image, progress)
}

func (r *Receiver) write(image *Image, progress Progress) error {
	if r.saved == nil && !r.isErased {
		return errors.New("the old firmware has to be backed up first")
	}
	if !r.isErased {
		if err := r.chip.resetAndHalt(); err != nil {
			return fmt.Errorf("nothing was changed: %w", err)
		}
	}
	if err := r.chip.checkWritable(); err != nil {
		return fmt.Errorf("nothing was changed: %w", err)
	}
	if err := r.writeAndVerify(image, progress); err != nil {
		text := "flashing stopped half-way, so the receiver does not work now. This can be repaired: " +
			"check the wires, unplug the battery and plug it in again, then flash again"
		if r.saved != nil {
			text += ". Your backup is safe in " + r.saved.Path
		}
		return fmt.Errorf("%s (%w)", text, err)
	}
	r.isErased = false
	r.saved = nil
	return r.chip.resetAndRun()
}

func (r *Receiver) writeAndVerify(image *Image, progress Progress) error {
	changed, err := r.findChanges(image, progress)
	if err != nil || len(changed) == 0 {
		return err
	}
	if err := r.chip.eraseSector(markSector); err != nil {
		return err
	}
	for i, address := range append(changed, markSector) {
		progress.say(StepWrite, i, len(changed)+1)
		if err := r.chip.writeSector(address, image.content[address:address+sectorSize]); err != nil {
			return err
		}
	}
	progress.say(StepWrite, len(changed)+1, len(changed)+1)

	// Compare after a restart, because the chip can still remember old flash contents.
	config := make([]byte, configSize)
	if err := r.chip.link.readWords(configStart, config); err != nil {
		return err
	}
	if !bytes.Equal(config, image.content[configStart:configStart+configSize]) {
		return errors.New("the chip did not take its configuration")
	}
	if err := r.chip.resetAndHalt(); err != nil {
		return err
	}
	content := make([]byte, sectorSize)
	for i, address := range image.sectors {
		progress.say(StepVerify, i, len(image.sectors))
		if err := r.chip.link.readWords(address, content); err != nil {
			return err
		}
		if !bytes.Equal(content, image.content[address:address+sectorSize]) {
			return fmt.Errorf("the new firmware is different at 0x%05X", address)
		}
	}
	progress.say(StepVerify, len(image.sectors), len(image.sectors))
	return nil
}

// findChanges returns the sectors that have to be written, in the best order for them. The first one of
// the flash comes last, because it has the start code and the bytes that could lock the chip.
func (r *Receiver) findChanges(image *Image, progress Progress) ([]uint32, error) {
	var changed []uint32
	isAnyChanged := false
	content := make([]byte, sectorSize)
	for i, address := range image.sectors {
		progress.say(StepCompare, i, len(image.sectors))
		if err := r.chip.link.readWords(address, content); err != nil {
			return nil, err
		}
		if bytes.Equal(content, image.content[address:address+sectorSize]) {
			continue
		}
		isAnyChanged = true
		if address != 0 && address != markSector {
			changed = append(changed, address)
		}
	}
	progress.say(StepCompare, len(image.sectors), len(image.sectors))
	if isAnyChanged {
		changed = append(changed, 0)
	}
	return changed, nil
}

// EraseLocked erases a locked chip, which cannot be backed up. The old firmware is lost.
// It takes up to a minute. Flash has to follow without closing the Receiver.
func (r *Receiver) EraseLocked(confirmation string, progress Progress) error {
	if confirmation != EraseConfirmation {
		return errors.New("erasing was not confirmed")
	}
	if err := r.chip.connect(); err != nil {
		return err
	}
	isLocked, err := r.chip.isLocked()
	if err != nil {
		return err
	}
	if !isLocked {
		return errors.New("the chip is not locked, so nothing was erased. Check it again and make a backup")
	}
	if err := r.chip.eraseEverything(func(step string) { progress.say(step, 0, 0) }); err != nil {
		return err
	}
	if r.serial, err = r.chip.identify(); err != nil {
		return err
	}
	r.saved, r.isErased = nil, true
	return nil
}
