package main

import (
	"os"
	"os/exec"
	"path/filepath"
)

// openWindow shows the page in a window of its own, without the bars of a browser. Every computer with Windows
// has Edge for that. Otherwise the page opens in the usual browser.
func openWindow(address string) error {
	folder, err := os.UserCacheDir()
	if err != nil {
		folder = os.TempDir()
	}
	for _, program := range browsers() {
		if _, err := os.Stat(program); err != nil {
			continue
		}
		window := exec.Command(program, "--app="+address, "--window-size=1060,720", "--no-first-run",
			"--no-default-browser-check", "--user-data-dir="+filepath.Join(folder, title))
		if window.Start() == nil {
			go window.Wait()
			return nil
		}
	}
	return openInUsualBrowser(address)
}
