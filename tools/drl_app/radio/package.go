package radio

import (
	"archive/zip"
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"path"
	"strconv"
	"strings"
	"time"
)

const (
	LatestRelease = "https://api.github.com/repos/antoshig13/drl-ctm2-d-elrs/releases/latest"
	packageName   = "radio-sd-card.zip"
	firmwareName  = "elrs-rx-mk22-v*.hex"
	toolsFolder   = "SCRIPTS/TOOLS"
	pilotsFolder  = "SCRIPTS/RACEDECK"
	maxSize       = 64 << 20
)

// Package is what goes onto the radio: its files by their path on the SD card, with / between folders.
type Package struct {
	Version string
	files   map[string][]byte

	HasApp   bool   // the release has this program too
	Firmware []byte // of the receiver, as .hex. Nothing when the release has none
}

func hashOf(data []byte) string {
	sum := sha256.Sum256(data)
	return hex.EncodeToString(sum[:])
}

// isOurPlace keeps everything inside the two folders this program looks after, whatever a zip or a record says.
func isOurPlace(name string) bool {
	if name != path.Clean(name) || strings.ContainsAny(name, "\\:*?\"<>|\x00") {
		return false
	}
	return path.Dir(name) == toolsFolder || strings.HasPrefix(name, pilotsFolder+"/")
}

func OpenPackage(data []byte, version string) (*Package, error) {
	archive, err := zip.NewReader(bytes.NewReader(data), int64(len(data)))
	if err != nil {
		return nil, err
	}
	result := &Package{Version: strings.TrimPrefix(strings.TrimSpace(version), "v"), files: map[string][]byte{}}
	total := 0
	for _, entry := range archive.File {
		if entry.FileInfo().IsDir() || !strings.HasPrefix(entry.Name, "SCRIPTS/") {
			continue // the empty folders of "New season" and the pattern guide are for the computer
		}
		if !isOurPlace(entry.Name) {
			return nil, fmt.Errorf("unexpected file in the package: %q", entry.Name)
		}
		reader, err := entry.Open()
		if err != nil {
			return nil, err
		}
		content, err := io.ReadAll(io.LimitReader(reader, maxSize))
		reader.Close()
		if err != nil {
			return nil, err
		}
		if total += len(content); total >= maxSize {
			return nil, errors.New("the package is too large")
		}
		result.files[entry.Name] = content
	}
	if len(result.files[toolsFolder+"/racedeck.lua"]) == 0 {
		return nil, errors.New("the package has no racedeck.lua")
	}
	return result, nil
}

// compareVersions of the form 1.4.0: below 0 when a is older than b.
func compareVersions(a, b string) int {
	partsOfA, partsOfB := versionParts(a), versionParts(b)
	for i := range partsOfA {
		if partsOfA[i] != partsOfB[i] {
			return partsOfA[i] - partsOfB[i]
		}
	}
	return 0
}

// IsNewer says whether version a came after version b.
func IsNewer(a, b string) bool { return compareVersions(a, b) > 0 }

func versionParts(version string) (parts [3]int) {
	version = strings.TrimPrefix(strings.TrimSpace(version), "v")
	if end := strings.IndexAny(version, "-+ "); end >= 0 {
		version = version[:end]
	}
	for i, text := range strings.SplitN(version, ".", 3) {
		parts[i], _ = strconv.Atoi(text)
	}
	return parts
}

func get(client *http.Client, url string) ([]byte, error) {
	request, err := http.NewRequest(http.MethodGet, url, nil)
	if err != nil {
		return nil, err
	}
	request.Header.Set("User-Agent", "drl-radio-installer")
	response, err := client.Do(request)
	if err != nil {
		return nil, err
	}
	defer response.Body.Close()
	if response.StatusCode != http.StatusOK {
		return nil, fmt.Errorf("the server answered %s", response.Status)
	}
	data, err := io.ReadAll(io.LimitReader(response.Body, maxSize+1))
	if err == nil && len(data) > maxSize {
		err = errors.New("the download is too large")
	}
	return data, err
}

type asset struct {
	Name   string `json:"name"`
	URL    string `json:"browser_download_url"`
	Digest string `json:"digest"`
}

func (file asset) get() ([]byte, error) {
	data, err := get(&http.Client{Timeout: 2 * time.Minute}, file.URL)
	if err == nil && file.Digest != "sha256:"+hashOf(data) {
		err = errors.New("the download of " + file.Name + " is damaged")
	}
	return data, err
}

// Download gets the package of the latest release, or nil when that is older than the built-in one.
func Download(url, olderThan string) (*Package, error) {
	var release struct {
		Tag    string  `json:"tag_name"`
		Assets []asset `json:"assets"`
	}
	answer, err := get(&http.Client{Timeout: 8 * time.Second}, url)
	if err != nil {
		return nil, err
	}
	if err := json.Unmarshal(answer, &release); err != nil {
		return nil, err
	}
	if compareVersions(release.Tag, olderThan) < 0 {
		return nil, nil
	}
	var pack *Package
	var firmware []byte
	hasApp := false
	for _, file := range release.Assets {
		isFirmware, _ := path.Match(firmwareName, file.Name)
		hasApp = hasApp || strings.HasPrefix(file.Name, "DRL-Pit-Crew")
		if file.Name != packageName && !isFirmware {
			continue
		}
		data, err := file.get()
		if err != nil {
			return nil, err
		}
		if isFirmware {
			firmware = data
		} else if pack, err = OpenPackage(data, release.Tag); err != nil {
			return nil, err
		}
	}
	if pack == nil {
		return nil, errors.New("the latest release has no " + packageName)
	}
	pack.HasApp, pack.Firmware = hasApp, firmware
	return pack, nil
}
