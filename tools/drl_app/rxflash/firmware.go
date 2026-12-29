package rxflash

import (
	"bufio"
	"bytes"
	"encoding/binary"
	"encoding/hex"
	"errors"
	"fmt"
	"strings"
)

// Kinds of firmware that can be found on a receiver.
const (
	FirmwareDRL     = "drl"
	FirmwareReborn  = "reborn"
	FirmwareEmpty   = "empty"
	FirmwareUnknown = "unknown"
	FirmwareBroken  = "broken" // flashing was interrupted. Flash again
)

// Firmware says what is on a receiver.
type Firmware struct {
	Kind    string `json:"kind"`
	Name    string `json:"name"`              // for the user
	Version string `json:"version,omitempty"` // only of DRL Racer4 Reborn
}

const (
	bootSize         = 0x4000
	applicationEnd   = 0x40000
	infoOffset       = 0x400
	infoSize         = 24
	infoMagic        = 0x4D545243
	infoProduct      = 0x43544D31
	infoNoProtection = 0xFFFFFFFF
	infoNotLocked    = 0xFFFFFFFE
	ramStart         = 0x1FFF0000
	ramEnd           = 0x20010000
	// This sector is erased first and written last, so that an interrupted flash can be seen.
	markSector        = bootSize
	drlPartsForProof  = 3
	drlTextStart      = 0x18000 // where the known revision has its texts
	drlTextEnd        = 0x20000
	configUnlockedSEC = 2
	configNoEraseMEEN = 2 << 4
)

// There are several revisions of DRL's firmware, so no exact copy is expected.
// These texts come from its different parts. A few of them are enough.
var drlParts = []string{
	"CTM2",
	"Dan protocol",
	"vTX message overflow",
	"No vTX connection",
	"SET_VTX_FREQ",
	"LORA_PARAMS",
	"AUTOKILLTIMEOUT",
	"RACE_MOD",
	"Drone Killed",
	"LoRa fifo overflow",
}

func rebornVersion(application []byte) (string, bool) {
	if len(application) < infoOffset+infoSize {
		return "", false
	}
	info := application[infoOffset:]
	if wordAt(info, 0) != infoMagic || wordAt(info, 4) != infoProduct || wordAt(info, 20) > applicationEnd-bootSize {
		return "", false
	}
	version := wordAt(info, 16)
	return fmt.Sprintf("%d.%d.%d", version>>16, version>>8&0xFF, version&0xFF), true
}

func rebornFirmware(version string) Firmware {
	return Firmware{Kind: FirmwareReborn, Name: "DRL Racer4 Reborn " + version, Version: version}
}

func isBlank(data []byte) bool {
	return len(bytes.Trim(data, "\xff")) == 0
}

// recognize needs the content of the whole flash.
func recognize(flash []byte) Firmware {
	if version, ok := rebornVersion(flash[bootSize:]); ok {
		return rebornFirmware(version)
	}
	if isBlank(flash[:configStart]) && isBlank(flash[configStart+configSize:applicationEnd]) {
		return Firmware{Kind: FirmwareEmpty, Name: "Empty chip"}
	}
	if isBlank(flash[markSector : markSector+sectorSize]) {
		return Firmware{Kind: FirmwareBroken, Name: "Unfinished flash"}
	}
	found := 0
	for _, part := range drlParts {
		if bytes.Contains(flash, []byte(part)) {
			found++
		}
	}
	if found >= drlPartsForProof && checkVectors(flash, 0, flashSize) == nil {
		return Firmware{Kind: FirmwareDRL, Name: "DRL's original firmware"}
	}
	return Firmware{Kind: FirmwareUnknown, Name: "Unknown firmware"}
}

// Image is a firmware that passed all checks.
type Image struct {
	Version string `json:"version"`
	content []byte // from address 0, gaps are 0xFF
	sectors []uint32
}

func checkVectors(flash []byte, first, last uint32) error {
	stack, entry := wordAt(flash, 0), wordAt(flash, 4)
	if stack < ramStart || stack > ramEnd || stack%4 != 0 {
		return errors.New("the firmware file is damaged (stack)")
	}
	if entry&1 == 0 || entry < first || entry >= last {
		return errors.New("the firmware file is damaged (start address)")
	}
	return nil
}

// checkConfig makes sure that the chip can still be read and flashed afterwards.
func checkConfig(flash []byte) error {
	config := flash[configStart : configStart+configSize]
	security := config[12]
	if wordAt(config, 8) != 0xFFFFFFFF || security&3 != configUnlockedSEC || security&0x30 == configNoEraseMEEN {
		return errors.New("this firmware would lock the chip, so it is not flashed")
	}
	return nil
}

// ParseHex reads elrs-rx-mk22-vX.Y.Z.hex and checks that it is a complete firmware for this receiver.
func ParseHex(file []byte) (*Image, error) {
	image := &Image{content: bytes.Repeat([]byte{0xFF}, applicationEnd)}
	isUsed := map[uint32]bool{}
	isGiven := make([]bool, applicationEnd)
	var base uint32
	isComplete := false
	lines := bufio.NewScanner(bytes.NewReader(file))
	for number := 1; lines.Scan(); number++ {
		line := strings.TrimSpace(lines.Text())
		if line == "" {
			continue
		}
		damaged := fmt.Errorf("the firmware file is damaged (line %d)", number)
		if line[0] != ':' {
			return nil, errors.New("this is not a .hex file. Use elrs-rx-mk22-v….hex, not ctm_rx.bin")
		}
		record, err := hex.DecodeString(line[1:])
		if err != nil || len(record) < 5 || len(record) != int(record[0])+5 || isComplete {
			return nil, damaged
		}
		var sum byte
		for _, value := range record {
			sum += value
		}
		if sum != 0 {
			return nil, damaged
		}
		data := record[4 : len(record)-1]
		switch record[3] {
		case 0:
			address := base + uint32(binary.BigEndian.Uint16(record[1:]))
			for i, value := range data {
				at := address + uint32(i)
				if at >= applicationEnd {
					return nil, errors.New("this firmware is not for this receiver (too large)")
				}
				image.content[at] = value
				isUsed[at/sectorSize] = true
				isGiven[at] = true
			}
		case 1:
			isComplete = true
		case 2, 4:
			if len(data) != 2 {
				return nil, damaged
			}
			base = uint32(binary.BigEndian.Uint16(data)) << 16
			if record[3] == 2 {
				base >>= 12
			}
		case 3, 5: // the start address, which the chip finds by itself
		default:
			return nil, damaged
		}
	}
	if lines.Err() != nil || !isComplete {
		return nil, errors.New("the firmware file is not complete. Download it again")
	}
	if err := image.check(); err != nil {
		return nil, err
	}
	end := bootSize + int(wordAt(image.content, bootSize+infoOffset+20))
	for _, isThere := range isGiven[bootSize:end] {
		if !isThere {
			return nil, errors.New("the firmware file is damaged (a part is missing)")
		}
	}
	for sector := uint32(0); sector < applicationEnd/sectorSize; sector++ {
		if isUsed[sector] {
			image.sectors = append(image.sectors, sector*sectorSize)
		}
	}
	return image, nil
}

func (image *Image) check() error {
	application := image.content[bootSize:]
	version, ok := rebornVersion(application)
	if !ok {
		return errors.New("this firmware is not for this receiver")
	}
	image.Version = version
	info := application[infoOffset:]
	size := wordAt(info, 20)
	if wordAt(info, 8) != infoNoProtection || wordAt(info, 12) != infoNotLocked ||
		size < infoOffset+infoSize || size > uint32(len(application)) || !isBlank(application[size:]) {
		return errors.New("the firmware file is damaged (header)")
	}
	if err := checkConfig(image.content); err != nil {
		return err
	}
	if err := checkVectors(image.content, configStart+configSize, bootSize); err != nil {
		return err
	}
	return checkVectors(application, bootSize, bootSize+size)
}

// parseBackup checks the content of a whole flash that was saved earlier.
func parseBackup(flash []byte) (*Image, error) {
	if len(flash) != flashSize {
		return nil, errors.New("this is not a backup of a receiver, which has exactly 512 KB")
	}
	firmware := recognize(flash)
	if firmware.Kind != FirmwareDRL && firmware.Kind != FirmwareReborn {
		return nil, errors.New("this file does not contain a receiver's firmware")
	}
	if err := checkConfig(flash); err != nil {
		return nil, err
	}
	image := &Image{Version: firmware.Version, content: flash}
	for address := uint32(0); address < flashSize; address += sectorSize {
		image.sectors = append(image.sectors, address)
	}
	return image, nil
}
