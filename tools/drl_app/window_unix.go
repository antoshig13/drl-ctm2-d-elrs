//go:build !windows

package main

import (
	"fmt"
	"os"
	"os/exec"
	"runtime"
)

func browsers() (programs []string) {
	if runtime.GOOS == "darwin" {
		return []string{
			"/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
			"/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge",
		}
	}
	for _, name := range []string{"google-chrome", "chromium", "chromium-browser", "microsoft-edge"} {
		if program, err := exec.LookPath(name); err == nil {
			programs = append(programs, program)
		}
	}
	return programs
}

func openInUsualBrowser(address string) error {
	if runtime.GOOS == "darwin" {
		return exec.Command("open", address).Run()
	}
	return exec.Command("xdg-open", address).Run()
}

func showMessage(text string) { fmt.Fprintln(os.Stderr, text) }

func stayAwake() {}
