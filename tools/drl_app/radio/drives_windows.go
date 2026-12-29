package radio

import (
	"syscall"
	"unsafe"
)

var (
	kernel32         = syscall.NewLazyDLL("kernel32.dll")
	getLogicalDrives = kernel32.NewProc("GetLogicalDrives")
	getDriveType     = kernel32.NewProc("GetDriveTypeW")
	setErrorMode     = kernel32.NewProc("SetErrorMode")
)

const (
	driveRemovable  = 2 // EdgeTX reports its storage as removable
	noDialogs       = 1 // or Windows asks for a disk when a card reader is empty
	lockVolume      = 0x90018
	dismountVolume  = 0x90020
	ejectMedia      = 0x2D4808
	readWrite       = syscall.GENERIC_READ | syscall.GENERIC_WRITE
	shareWithOthers = syscall.FILE_SHARE_READ | syscall.FILE_SHARE_WRITE
)

func drives() (roots []string) {
	setErrorMode.Call(noDialogs)
	mask, _, _ := getLogicalDrives.Call()
	for i := 0; i < 26; i++ {
		root := string(rune('A'+i)) + `:\`
		if mask>>i&1 == 0 {
			continue
		}
		if kind, _, _ := getDriveType.Call(uintptr(unsafe.Pointer(utf16(root)))); kind == driveRemovable {
			roots = append(roots, root)
		}
	}
	return roots
}

func utf16(text string) *uint16 {
	pointer, _ := syscall.UTF16PtrFromString(text)
	return pointer
}

// Eject finishes all writing, so that the cable can be pulled.
func Eject(root string) error {
	volume, err := syscall.CreateFile(utf16(`\\.\`+root[:2]), readWrite, shareWithOthers, nil, syscall.OPEN_EXISTING, 0, 0)
	if err != nil {
		return err
	}
	defer syscall.CloseHandle(volume)
	for _, step := range []uint32{lockVolume, dismountVolume, ejectMedia} {
		var length uint32
		if err := syscall.DeviceIoControl(volume, step, nil, 0, nil, 0, &length, nil); err != nil {
			return err
		}
	}
	return nil
}
