package rxflash

import (
	"fmt"
	"sort"
	"strings"
	"time"
)

const (
	segger = "VID_1366"
	st     = "VID_0483"
)

// USB product numbers of the ST-Links with version 2 or 3. All others of ST are something else.
var stLinks = map[string]string{
	"3748": "ST-Link V2",
	"374A": "ST-Link V2-1",
	"374B": "ST-Link V2-1",
	"3752": "ST-Link V2-1",
	"374E": "ST-Link V3",
	"374F": "ST-Link V3",
	"3753": "ST-Link V3",
	"3754": "ST-Link V3",
	"3755": "ST-Link V3",
	"3757": "ST-Link V3",
}

// Opening every device each second would disturb it, so what was found is remembered.
var knownNames = map[string]knownName{}

type knownName struct {
	name string
	at   time.Time
}

// A device without a name can be one whose driver is not ready yet.
const retryNameless = 10 * time.Second

func nameOf(path string, ask func(path string) string) string {
	known, isKnown := knownNames[path]
	if !isKnown || known.name == "" && time.Since(known.at) > retryNameless {
		known = knownName{ask(path), time.Now()}
		knownNames[path] = known
	}
	return known.name
}

func findProbes() ([]ProbeInfo, error) {
	devices, err := listUsbDevices()
	if err != nil {
		return nil, err
	}
	var probes []ProbeInfo
	seen := map[string]bool{}    // ST-Link and J-Link have several entries, one for each function
	hasBulk := map[string]bool{} // these are found a second time as HID
	stProblems := map[string]ProbeInfo{}
	for _, device := range devices {
		id := strings.ToUpper(device.instance)
		if strings.Contains(id, segger) {
			serial := id[strings.LastIndex(id, `\`)+1:]
			if !strings.Contains(id, "&MI_") && !seen[id] {
				seen[id] = true
				probes = append(probes, jLinkProbe(id, serial))
			}
			continue
		}
		if strings.Contains(id, st) {
			name, isStLink := stLinks[between(id, "PID_", 4)]
			if !isStLink {
				continue
			}
			key := id[strings.Index(id, "PID_"):][:8]
			if len(device.paths) == 0 {
				stProblems[key] = ProbeInfo{ID: id, Name: name, Kind: KindStLink,
					Problem: "The ST-Link needs its driver. Install STSW-LINK009 from st.com, then plug it in again"}
				continue
			}
			if !seen[device.paths[0]] {
				seen[device.paths[0]] = true
				seen[key] = true
				path := device.paths[0]
				probes = append(probes, ProbeInfo{ID: path, Name: name, Kind: KindStLink,
					open: func() (usbPort, error) { return openBulk(path) }})
			}
			continue
		}
		for _, path := range device.paths {
			name := nameOf(path, bulkInterfaceName)
			if strings.Contains(name, "CMSIS-DAP") {
				hasBulk[usbNumber(id)] = true
				probes = append(probes, ProbeInfo{ID: path, Name: name, Kind: KindCmsisDap,
					open: func() (usbPort, error) { return openBulk(path) }})
			}
		}
	}
	for key, probe := range stProblems {
		if !seen[key] {
			probes = append(probes, probe)
		}
	}
	paths, err := listHidPaths()
	if err != nil {
		return nil, err
	}
	for _, path := range paths {
		name := nameOf(path, hidName)
		if strings.Contains(name, "CMSIS-DAP") && !hasBulk[usbNumber(strings.ToUpper(path))] {
			probes = append(probes, ProbeInfo{ID: path, Name: name, Kind: KindCmsisDap,
				open: func() (usbPort, error) { return openHid(path) }})
		}
	}
	sort.SliceStable(probes, func(a, b int) bool { return probes[a].Problem == "" && probes[b].Problem != "" })
	return probes, nil
}

// between returns the characters that follow a mark.
func between(text, mark string, length int) string {
	start := strings.Index(text, mark)
	if start < 0 || start+len(mark)+length > len(text) {
		return ""
	}
	return text[start+len(mark):][:length]
}

// usbNumber is the vendor and the product.
func usbNumber(id string) string {
	return fmt.Sprintf("%s:%s", between(id, "VID_", 4), between(id, "PID_", 4))
}
