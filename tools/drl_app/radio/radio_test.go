package radio

import (
	"archive/zip"
	"bytes"
	"errors"
	"fmt"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"reflect"
	"sort"
	"strings"
	"testing"

	"drlapp/disk"
)

const (
	tools  = "SCRIPTS/TOOLS/"
	pilots = "SCRIPTS/RACEDECK/"
)

func newZip(files map[string]string) []byte {
	var buffer bytes.Buffer
	archive := zip.NewWriter(&buffer)
	for name, content := range files {
		file, _ := archive.Create(name)
		file.Write([]byte(content))
	}
	archive.Close()
	return buffer.Bytes()
}

func newPackage(t *testing.T, version string, changes map[string]string) *Package {
	files := map[string]string{
		tools + "racedeck.lua":              "-- TNS|DRL Race Deck|TNE " + version,
		tools + "pitstop.lua":               "-- TNS|DRL OTA Pit Stop|TNE",
		tools + "ctm_rx.bin":                "firmware",
		pilots + "drone.png":                "drone",
		pilots + "2025/03 Red/ChrisM.png":   "chris",
		pilots + "2025/20 Blue/Headsup.png": "headsup",
		"Pattern guide.png":                 "guide",
		"New season/03 Red (steady)/":       "",
	}
	for name, content := range changes {
		if files[name] = content; content == "" {
			delete(files, name)
		}
	}
	pack, err := OpenPackage(newZip(files), version)
	if err != nil {
		t.Fatal(err)
	}
	return pack
}

func newCard(t *testing.T, files map[string]string) *Card {
	root := t.TempDir()
	put(t, root, map[string]string{"RADIO/radio.yml": "checksum: 1\nsemver: 2.11.0\nboard: tx16s\n", "MODELS/model01.yml": "m"})
	put(t, root, files)
	card := OpenCard(root)
	if card == nil {
		t.Fatal("no radio found")
	}
	return card
}

func put(t *testing.T, root string, files map[string]string) {
	for name, content := range files {
		file := filepath.Join(root, filepath.FromSlash(name))
		os.MkdirAll(filepath.Dir(file), 0o755)
		if err := os.WriteFile(file, []byte(content), 0o644); err != nil {
			t.Fatal(err)
		}
	}
}

func contents(card *Card) map[string]string {
	files := map[string]string{}
	filepath.Walk(card.Root, func(file string, info os.FileInfo, _ error) error {
		if !info.IsDir() {
			data, _ := os.ReadFile(file)
			name, _ := filepath.Rel(card.Root, file)
			files[filepath.ToSlash(name)] = string(data)
		}
		return nil
	})
	return files
}

func mustInstall(t *testing.T, card *Card, pack *Package) *Report {
	t.Helper()
	report, err := Install(card, pack, func(string, int, int) {})
	if err != nil {
		t.Fatal(err)
	}
	return report
}

// expect compares the whole SD card: the settings, the record and the package are always there.
func expect(t *testing.T, card *Card, pack *Package, others map[string]string) {
	t.Helper()
	want := map[string]string{"RADIO/radio.yml": "checksum: 1\nsemver: 2.11.0\nboard: tx16s\n", "MODELS/model01.yml": "m"}
	for name, content := range pack.files {
		want[name] = string(content)
	}
	for name, content := range others {
		if want[name] = content; content == "" {
			delete(want, name)
		}
	}
	got := contents(card)
	if got[recordName] == "" {
		t.Error("there is no record")
	}
	delete(got, recordName)
	if !reflect.DeepEqual(got, want) {
		t.Errorf("on the SD card:\n%v\nexpected:\n%v", keys(got), keys(want))
	}
}

func keys(files map[string]string) string {
	var lines []string
	for name, content := range files {
		lines = append(lines, fmt.Sprintf("  %s = %.30q", name, content))
	}
	sort.Strings(lines)
	return strings.Join(lines, "\n")
}

func TestFirstInstallAndAgain(t *testing.T) {
	card, pack := newCard(t, nil), newPackage(t, "1.4.0", nil)
	if report := mustInstall(t, card, pack); len(report.Written) != 6 {
		t.Error(report)
	}
	expect(t, card, pack, nil)
	put(t, card.Root, map[string]string{tools + "racedeck.luac": "compiled from this version"})
	if report := mustInstall(t, card, pack); !reflect.DeepEqual(*report, Report{}) {
		t.Error("the second time changed something:", report)
	}
}

func TestOldVersionsGoAndOtherFilesStay(t *testing.T) {
	others := map[string]string{
		tools + "elrsV3.lua":                "-- TNS|ExpressLRS|TNE",
		tools + "elrsV3.luac":               "x",
		"SCRIPTS/TELEMETRY/mine.lua":        "x",
		pilots + "2026/54 Red-Blue/Me.png":  "me",
		pilots + "2025/66 White/Friend.png": "friend",
	}
	card, pack := newCard(t, others), newPackage(t, "1.4.0", nil)
	put(t, card.Root, map[string]string{
		tools + "racedeck.lua":           "-- TNS|DRL Race Deck|TNE old",
		tools + "racedeck.luac":          "old",
		tools + "pitstop.luac":           "old",
		tools + "racedeck (1).lua":       "-- TNS|DRL Race Deck|TNE older",
		tools + "ctmvtx.lua":             "-- TNS|CTM VTX|TNE",
		tools + "ctmvtx.luac":            "old",
		tools + "ctmupd.lua":             "old",
		tools + "ctmupd.luac":            "old",
		"SCRIPTS/CTMVTX/2025/chrism.png": "chris",
		pilots + "2025/headsup.png":      "headsup",
	})
	mustInstall(t, card, pack)
	expect(t, card, pack, others)
	if _, err := os.Stat(filepath.Join(card.Root, "SCRIPTS", "CTMVTX")); err == nil {
		t.Error("the empty old folder is still there")
	}
}

// The script was copied by hand, but the radio still has the compiled old one.
func TestStaleCompiledScript(t *testing.T) {
	card, pack := newCard(t, nil), newPackage(t, "1.4.0", nil)
	for name, content := range pack.files {
		put(t, card.Root, map[string]string{name: string(content)})
	}
	put(t, card.Root, map[string]string{tools + "racedeck.luac": "old"})
	mustInstall(t, card, pack)
	expect(t, card, pack, nil)
}

func TestNewRelease(t *testing.T) {
	card := newCard(t, nil)
	mustInstall(t, card, newPackage(t, "1.4.0", map[string]string{tools + "extra.lua": "a script", tools + "ctm_old.bin": "x"}))
	put(t, card.Root, map[string]string{tools + "extra.luac": "x", tools + "racedeck.luac": "x"})
	pack := newPackage(t, "1.10.0", map[string]string{ // Chris has another color, and a new picture for Headsup
		pilots + "2025/03 Red/ChrisM.png":   "",
		pilots + "2025/06 White/ChrisM.png": "chris",
		pilots + "2025/20 Blue/Headsup.png": "headsup 2",
	})
	mustInstall(t, card, pack)
	expect(t, card, pack, nil)

	before := contents(card)
	if _, err := Install(card, newPackage(t, "1.9.0", nil), func(string, int, int) {}); err != ErrNewer {
		t.Error("an older version was installed over a newer one:", err)
	}
	if !reflect.DeepEqual(before, contents(card)) {
		t.Error("files changed")
	}
}

func TestInstalledVersion(t *testing.T) {
	first, second := newPackage(t, "1.4.0", nil), newPackage(t, "1.5.0", nil)
	card := newCard(t, nil)
	check := func(want string) {
		t.Helper()
		if got := InstalledVersion(card, second); got != want {
			t.Errorf("%q instead of %q", got, want)
		}
	}
	check("")
	put(t, card.Root, map[string]string{tools + "ctmvtx.lua": "x"})
	check("older")
	mustInstall(t, card, first)
	check("1.4.0")
	mustInstall(t, card, second)
	check("1.5.0")
	put(t, card.Root, map[string]string{tools + "racedeck.lua": "copied by hand"})
	check("older")
}

func TestNotEnoughSpace(t *testing.T) {
	card := newCard(t, map[string]string{tools + "ctmvtx.lua": "x", "RACEDECK/2026/54 Red-Blue/Me.png": "me"})
	before, pack := contents(card), newPackage(t, "1.4.0", nil)
	stop := disk.Pretend(100_000)
	defer stop()
	_, err := Install(card, pack, func(string, int, int) {})
	var full *disk.FullError
	if !errors.As(err, &full) || !reflect.DeepEqual(before, contents(card)) {
		t.Error("something was changed, or the wrong error:", err)
	}
	stop()
	mustInstall(t, card, pack)
	defer disk.Pretend(0)()
	mustInstall(t, card, pack) // nothing to copy, so a full card is fine
}

func TestPilotsWithoutPictures(t *testing.T) {
	mine := map[string]string{pilots + "2026/54 Red-Blue/Me.png": "me"}
	big := map[string]string{pilots + "2025/03 Red/ChrisM.png": strings.Repeat("c", 300_000)}
	empty := map[string]string{pilots + "2025/03 Red/ChrisM.png": "", pilots + "2025/20 Blue/Headsup.png": ""}
	check := func(card *Card, report *Report) {
		t.Helper()
		files := contents(card)
		for name := range empty {
			if content, exists := files[name]; !exists || content != "" {
				t.Errorf("%s: %q", name, content)
			}
		}
		if len(report.NoRoom) != 2 || files[tools+"racedeck.lua"] == "" || files[pilots+"2026/54 Red-Blue/Me.png"] != "me" {
			t.Error(report)
		}
	}
	card, pack := newCard(t, mine), newPackage(t, "1.4.0", big)
	stop := disk.Pretend(500_000)
	defer func() { stop() }()
	check(card, mustInstall(t, card, pack))
	stop()
	mustInstall(t, card, pack) // there is room now, so the pictures come back
	expect(t, card, pack, mine)

	// A new version of the scripts only fits when our pictures go.
	stop = disk.Pretend(200_000)
	pack = newPackage(t, "1.5.0", map[string]string{pilots + "2025/03 Red/ChrisM.png": big[pilots+"2025/03 Red/ChrisM.png"],
		tools + "pitstop.lua": strings.Repeat("p", 150_000)})
	check(card, mustInstall(t, card, pack))
}

func TestOwnPilotsStay(t *testing.T) {
	card, pack := newCard(t, nil), newPackage(t, "1.4.0", nil)
	mustInstall(t, card, pack)
	os.MkdirAll(filepath.Join(card.Root, pilots, "2025/08 Maroon"), 0o755)
	os.Rename(filepath.Join(card.Root, pilots, "2025/03 Red/ChrisM.png"), filepath.Join(card.Root, pilots, "2025/08 Maroon/ChrisM.png"))
	put(t, card.Root, map[string]string{pilots + "2025/20 Blue/Headsup.png": "my own picture"})
	pack = newPackage(t, "1.5.0", map[string]string{pilots + "2025/20 Blue/Headsup.png": "a new picture"})
	for range 2 {
		if report := mustInstall(t, card, pack); len(report.Kept) != 2 {
			t.Error(report)
		}
		expect(t, card, pack, map[string]string{
			pilots + "2025/03 Red/ChrisM.png":    "",
			pilots + "2025/08 Maroon/ChrisM.png": "chris",
			pilots + "2025/20 Blue/Headsup.png":  "my own picture",
		})
	}
}

// The same pattern under a shorter folder name must not show the pilot twice.
func TestRenamedPatternFolder(t *testing.T) {
	card, pack := newCard(t, map[string]string{pilots + "2025/3/chrism.png": "chris"}), newPackage(t, "1.4.0", nil)
	mustInstall(t, card, pack)
	expect(t, card, pack, nil)
}

func TestPilotsInTheWrongPlace(t *testing.T) {
	for _, place := range wrongPlaces {
		card, pack := newCard(t, map[string]string{
			place + "/drone.png":               "drone",
			place + "/2025/03 Red/ChrisM.png":  "chris",
			place + "/2026/54 Red-Blue/Me.png": "me",
		}), newPackage(t, "1.4.0", nil)
		mustInstall(t, card, pack)
		expect(t, card, pack, map[string]string{pilots + "2026/54 Red-Blue/Me.png": "me"})
		if _, err := os.Stat(filepath.Join(card.Root, place)); err == nil {
			t.Error("still there:", place)
		}
	}
}

func TestRecordCannotReachOtherFiles(t *testing.T) {
	card, pack := newCard(t, map[string]string{
		recordName: `{"version":"1.0.0","files":{"MODELS/model01.yml":"x","SCRIPTS/TOOLS/../../RADIO/radio.yml":"x"}}`,
	}), newPackage(t, "1.4.0", nil)
	mustInstall(t, card, pack)
	expect(t, card, pack, nil)
}

func TestBadPackages(t *testing.T) {
	good := map[string]string{tools + "racedeck.lua": "x"}
	for _, name := range []string{"SCRIPTS/../RADIO/radio.yml", "SCRIPTS/TELEMETRY/a.lua", "SCRIPTS/TOOLS/a\\b", "SCRIPTS/RACEDECK/../../a"} {
		if _, err := OpenPackage(newZip(map[string]string{tools + "racedeck.lua": "x", name: "x"}), "1"); err == nil {
			t.Error("accepted", name)
		}
	}
	if _, err := OpenPackage(newZip(good), "1"); err != nil {
		t.Error(err)
	}
	if _, err := OpenPackage(newZip(nil), "1"); err == nil {
		t.Error("accepted an empty package")
	}
}

func TestWhichRadios(t *testing.T) {
	for settings, isFine := range map[string]bool{
		"semver: 2.11.0\nboard: tx16s": true, "semver: \"2.10.5\"\r\nboard: \"tx15\"\r\n": true, "x: 1": true,
		"semver: 2.11.0\nboard: boxer": false, "semver: 2.5.0\nboard: tx16s": false,
	} {
		card := newCard(t, map[string]string{"RADIO/radio.yml": settings})
		if (card.Problem() == "") != isFine {
			t.Errorf("%q: %q", settings, card.Problem())
		}
	}
	if OpenCard(t.TempDir()) != nil {
		t.Error("an empty drive is not a radio")
	}
}

func TestDownload(t *testing.T) {
	data := newZip(map[string]string{tools + "racedeck.lua": "x"})
	digest := hashOf(data)
	server := httptest.NewServer(http.HandlerFunc(func(answer http.ResponseWriter, request *http.Request) {
		if request.URL.Path == "/zip" {
			answer.Write(data)
			return
		}
		fmt.Fprintf(answer, `{"tag_name":"v1.10.0","assets":[
			{"name":"elrs-rx-mk22-v1.10.0.hex","digest":"sha256:%[1]s","browser_download_url":"http://%[2]s/zip"},
			{"name":"DRL-Pit-Crew-windows.exe","browser_download_url":"http://%[2]s/none"},{"name":"radio-sd-card.zip","digest":"sha256:%[1]s","browser_download_url":"http://%[2]s/zip"}]}`, digest, request.Host)
	}))
	defer server.Close()
	if pack, err := Download(server.URL, "1.9.0"); err != nil || pack.Version != "1.10.0" || !pack.HasApp || !bytes.Equal(pack.Firmware, data) {
		t.Error(pack, err)
	}
	if pack, err := Download(server.URL, "1.11.0"); err != nil || pack != nil {
		t.Error("an older release was taken:", pack, err)
	}
	digest = strings.Repeat("0", 64)
	if _, err := Download(server.URL, "1.9.0"); err == nil {
		t.Error("a damaged download was accepted")
	}
}
