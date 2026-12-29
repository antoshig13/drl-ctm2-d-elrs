//go:build !windows

package radio

import (
	"os/exec"
	"path/filepath"
	"runtime"
)

func drives() (roots []string) {
	patterns := []string{"/media/*", "/media/*/*", "/run/media/*/*", "/mnt/*"}
	if runtime.GOOS == "darwin" {
		patterns = []string{"/Volumes/*"}
	}
	for _, pattern := range patterns {
		found, _ := filepath.Glob(pattern)
		roots = append(roots, found...)
	}
	return roots
}

// Eject finishes all writing, so that the cable can be pulled.
func Eject(root string) error {
	if runtime.GOOS == "darwin" {
		return exec.Command("diskutil", "eject", root).Run()
	}
	device, err := exec.Command("findmnt", "-no", "SOURCE", "--mountpoint", root).Output()
	if err != nil {
		return err
	}
	return exec.Command("udisksctl", "unmount", "--no-user-interaction", "-b", string(trimNewline(device))).Run()
}

func trimNewline(text []byte) []byte {
	for len(text) > 0 && text[len(text)-1] == '\n' {
		text = text[:len(text)-1]
	}
	return text
}
