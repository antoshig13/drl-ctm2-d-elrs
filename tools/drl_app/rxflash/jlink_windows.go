package rxflash

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

const (
	jLinkFile = "JLink_x64.dll"
	jLinkSwd  = 1
	jLinkKHz  = 2000
)

// findJLinkLibrary returns SEGGER's library, which comes with the driver of the J-Link.
func findJLinkLibrary() string {
	var found []string
	for _, variable := range []string{"ProgramW6432", "ProgramFiles", "ProgramFiles(x86)"} {
		if folder := os.Getenv(variable); folder != "" {
			files, _ := filepath.Glob(filepath.Join(folder, "SEGGER", "JLink*", jLinkFile))
			sort.Strings(files)
			found = append(files, found...)
		}
	}
	if len(found) == 0 {
		return ""
	}
	return found[len(found)-1]
}

func jLinkProbe(id, serial string) ProbeInfo {
	probe := ProbeInfo{ID: id, Name: "J-Link", Kind: KindJLink}
	library := findJLinkLibrary()
	if library == "" {
		probe.Problem = "The J-Link needs SEGGER's software. Install the J-Link Software Pack (64-bit) from segger.com, then try again"
		return probe
	}
	probe.openLink = func() (link, error) { return openJLink(library, serial) }
	return probe
}

type jLink struct {
	registers
	library *syscall.LazyDLL
	isReset bool
}

func openJLink(library, serial string) (link, error) {
	j := &jLink{library: syscall.NewLazyDLL(library)}
	j.registers.wire = j
	if err := j.library.Load(); err != nil {
		return nil, fmt.Errorf("SEGGER's software for the J-Link does not start: %w", err)
	}
	// Windows shows the serial number with zeros in front. A J-Link without one is the only one.
	if number, err := strconv.ParseUint(strings.TrimLeft(serial, "0"), 10, 32); err == nil {
		if result, err := j.call("JLINKARM_EMU_SelectByUSBSN", uintptr(number)); err != nil {
			return nil, err
		} else if result < 0 {
			return nil, errors.New("the J-Link is not plugged in any more")
		}
	}
	message, err := j.callForPointer("JLINKARM_OpenEx", 0, 0)
	if err != nil {
		return nil, err
	}
	if message != 0 {
		_, _ = j.call("JLINKARM_Close")
		return nil, errors.New("the J-Link does not open. Close other programs that use it, and plug it in again")
	}
	for _, command := range []string{"SuppressInfoUpdateFW", "SuppressControlPanel"} {
		text, _ := syscall.BytePtrFromString(command)
		answer := make([]byte, 336)
		_, _ = j.call("JLINKARM_ExecCommand", uintptr(unsafe.Pointer(text)), uintptr(unsafe.Pointer(&answer[0])), uintptr(len(answer)))
	}
	return j, nil
}

// The directive keeps memory in its place whose address is among the arguments.
//
//go:uintptrescapes
func (j *jLink) callForPointer(name string, arguments ...uintptr) (uintptr, error) {
	function := j.library.NewProc(name)
	if err := function.Find(); err != nil {
		return 0, errors.New("SEGGER's software for the J-Link is too old. Install a new one from segger.com")
	}
	result, _, _ := function.Call(arguments...)
	return result, nil
}

//go:uintptrescapes
func (j *jLink) call(name string, arguments ...uintptr) (int32, error) {
	result, err := j.callForPointer(name, arguments...)
	return int32(uint32(result)), err
}

func (j *jLink) connect() (uint32, error) {
	if result, err := j.call("JLINKARM_TIF_Select", jLinkSwd); err != nil {
		return 0, err
	} else if result != 0 {
		return 0, errors.New("the J-Link does not support SWD")
	}
	if _, err := j.call("JLINKARM_SetSpeed", jLinkKHz); err != nil {
		return 0, err
	}
	nothing := [1]byte{}
	if result, err := j.call("JLINKARM_CORESIGHT_Configure", uintptr(unsafe.Pointer(&nothing[0]))); err != nil {
		return 0, err
	} else if result < 0 {
		return 0, ErrNoChip
	}
	values, err := j.transfer([]dapAccess{{request: dpIDR | requestRead}})
	if err != nil || values[0] == 0 || values[0] == 0xFFFFFFFF {
		return 0, ErrNoChip
	}
	return values[0], j.wakeUp()
}

func (j *jLink) transfer(accesses []dapAccess) ([]uint32, error) {
	var values []uint32
	for _, access := range accesses {
		register, isAP := uintptr(access.request>>2&3), uintptr(access.request&requestAP)
		var result int32
		var err error
		if access.isRead() {
			var value uint32
			result, err = j.call("JLINKARM_CORESIGHT_ReadAPDPReg", register, isAP, uintptr(unsafe.Pointer(&value)))
			values = append(values, value)
		} else {
			result, err = j.call("JLINKARM_CORESIGHT_WriteAPDPReg", register, isAP, uintptr(access.value))
		}
		if err != nil {
			return nil, err
		}
		if result < 0 {
			_ = j.clearErrors()
			return nil, errors.New("the chip did not answer the J-Link. Check the wires and the battery")
		}
	}
	return values, nil
}

func (j *jLink) readBlock(request byte, buffer []byte) (int, error) {
	accesses := make([]dapAccess, len(buffer)/4)
	for i := range accesses {
		accesses[i].request = request
	}
	values, err := j.transfer(accesses)
	if err != nil {
		return 0, err
	}
	for i, value := range values {
		putWord(buffer, i*4, value)
	}
	return len(values) * 4, nil
}

func (j *jLink) clearErrors() error {
	result, err := j.call("JLINKARM_CORESIGHT_WriteAPDPReg", dpAbort, 0, abortClearErrors)
	if err == nil && result < 0 {
		err = ErrNoChip
	}
	return err
}

func (j *jLink) setReset(isLow bool) error {
	name := "JLINKARM_SetRESET"
	if isLow {
		name = "JLINKARM_ClrRESET"
	}
	j.isReset = isLow
	_, err := j.call(name)
	time.Sleep(10 * time.Millisecond)
	return err
}

func (j *jLink) close() error {
	if j.isReset {
		_ = j.setReset(false)
	}
	_, err := j.call("JLINKARM_Close")
	return err
}
