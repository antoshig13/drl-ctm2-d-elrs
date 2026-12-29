package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"syscall"
	"unsafe"
)

func browsers() (programs []string) {
	for _, program := range []string{`Microsoft\Edge\Application\msedge.exe`, `Google\Chrome\Application\chrome.exe`} {
		for _, folder := range []string{"ProgramFiles(x86)", "ProgramFiles", "LocalAppData"} {
			programs = append(programs, filepath.Join(os.Getenv(folder), program))
		}
	}
	return programs
}

func openInUsualBrowser(address string) error {
	return exec.Command("rundll32", "url.dll,FileProtocolHandler", address).Run()
}

func showMessage(text string) {
	const information = 0x40
	message, _ := syscall.UTF16PtrFromString(text)
	caption, _ := syscall.UTF16PtrFromString(title)
	syscall.NewLazyDLL("user32.dll").NewProc("MessageBoxW").Call(0,
		uintptr(unsafe.Pointer(message)), uintptr(unsafe.Pointer(caption)), information)
}

// stayAwake starts the time again after which Windows goes to sleep.
func stayAwake() {
	const systemRequired = 1
	syscall.NewLazyDLL("kernel32.dll").NewProc("SetThreadExecutionState").Call(systemRequired)
}
