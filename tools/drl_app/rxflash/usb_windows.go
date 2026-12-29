package rxflash

import (
	"errors"
	"fmt"
	"path/filepath"
	"runtime"
	"syscall"
	"time"
	"unsafe"
)

// Windows' own libraries, always from its system folder, so that no file next to the program is loaded instead.
var (
	setupapi = systemLibrary("setupapi.dll")
	winusb   = systemLibrary("winusb.dll")
	hidLib   = systemLibrary("hid.dll")
	kernel   = systemLibrary("kernel32.dll")

	getClassDevs       = setupapi.NewProc("SetupDiGetClassDevsW")
	enumDeviceInfo     = setupapi.NewProc("SetupDiEnumDeviceInfo")
	getInstanceID      = setupapi.NewProc("SetupDiGetDeviceInstanceIdW")
	openDevRegKey      = setupapi.NewProc("SetupDiOpenDevRegKey")
	enumInterfaces     = setupapi.NewProc("SetupDiEnumDeviceInterfaces")
	getInterfaceDetail = setupapi.NewProc("SetupDiGetDeviceInterfaceDetailW")
	destroyList        = setupapi.NewProc("SetupDiDestroyDeviceInfoList")

	usbInitialize    = winusb.NewProc("WinUsb_Initialize")
	usbFree          = winusb.NewProc("WinUsb_Free")
	usbQueryIface    = winusb.NewProc("WinUsb_QueryInterfaceSettings")
	usbQueryPipe     = winusb.NewProc("WinUsb_QueryPipe")
	usbSetPolicy     = winusb.NewProc("WinUsb_SetPipePolicy")
	usbGetDescriptor = winusb.NewProc("WinUsb_GetDescriptor")
	usbReadPipe      = winusb.NewProc("WinUsb_ReadPipe")
	usbWritePipe     = winusb.NewProc("WinUsb_WritePipe")
	usbFlushPipe     = winusb.NewProc("WinUsb_FlushPipe")

	hidGuid          = hidLib.NewProc("HidD_GetHidGuid")
	hidProduct       = hidLib.NewProc("HidD_GetProductString")
	hidPreparsed     = hidLib.NewProc("HidD_GetPreparsedData")
	hidFreePreparsed = hidLib.NewProc("HidD_FreePreparsedData")
	hidFlushQueue    = hidLib.NewProc("HidD_FlushQueue")
	hidCaps          = hidLib.NewProc("HidP_GetCaps")

	createEvent         = kernel.NewProc("CreateEventW")
	resetEvent          = kernel.NewProc("ResetEvent")
	getOverlappedResult = kernel.NewProc("GetOverlappedResult")
)

func systemLibrary(name string) *syscall.LazyDLL {
	buffer := make([]uint16, syscall.MAX_PATH)
	get := syscall.NewLazyDLL("kernel32.dll").NewProc("GetSystemDirectoryW") // kernel32 is always loaded already
	_, _, _ = get.Call(uintptr(unsafe.Pointer(&buffer[0])), uintptr(len(buffer)))
	return syscall.NewLazyDLL(filepath.Join(syscall.UTF16ToString(buffer), name))
}

type guid struct {
	data1        uint32
	data2, data3 uint16
	data4        [8]byte
}

type deviceInfo struct {
	size     uint32
	class    guid
	instance uint32
	reserved uintptr
}

type interfaceInfo struct {
	size     uint32
	class    guid
	flags    uint32
	reserved uintptr
}

const (
	onlyPresent     = 0x02
	allClasses      = 0x04
	withInterface   = 0x10
	globalScope     = 1
	deviceKey       = 1
	detailSize      = 8 // of SP_DEVICE_INTERFACE_DETAIL_DATA_W in a 64-bit program
	overlappedFlag  = 0x40000000
	errorIOPending  = syscall.Errno(997)
	pipeTimeout     = 3
	directionIn     = 0x80
	stringType      = 3
	pipeBulk        = 2
	englishLanguage = 0x0409
	hidReportSizes  = 4 // the position in HIDP_CAPS, in bytes
	hidpSuccess     = 0x00110000
)

// usbDevice is a present USB device, or one function of it, with the names under which WinUSB opens it.
type usbDevice struct {
	instance string
	paths    []string
}

func listUsbDevices() ([]usbDevice, error) {
	enumerator, _ := syscall.UTF16PtrFromString("USB")
	list, _, err := getClassDevs.Call(0, uintptr(unsafe.Pointer(enumerator)), 0, onlyPresent|allClasses)
	if syscall.Handle(list) == syscall.InvalidHandle {
		return nil, fmt.Errorf("Windows does not list its USB devices: %w", err)
	}
	defer destroyList.Call(list)
	var devices []usbDevice
	for index := uintptr(0); ; index++ {
		info := deviceInfo{}
		info.size = uint32(unsafe.Sizeof(info))
		if ok, _, _ := enumDeviceInfo.Call(list, index, uintptr(unsafe.Pointer(&info))); ok == 0 {
			return devices, nil
		}
		name := make([]uint16, 512)
		if ok, _, _ := getInstanceID.Call(list, uintptr(unsafe.Pointer(&info)), uintptr(unsafe.Pointer(&name[0])), uintptr(len(name)), 0); ok == 0 {
			continue
		}
		device := usbDevice{instance: syscall.UTF16ToString(name)}
		for _, class := range interfaceClasses(list, &info) {
			paths, _ := listInterfaces(&class, device.instance)
			device.paths = append(device.paths, paths...)
		}
		devices = append(devices, device)
	}
}

// interfaceClasses reads which classes a WinUSB device registered when its driver was installed.
func interfaceClasses(list uintptr, info *deviceInfo) []guid {
	key, _, _ := openDevRegKey.Call(list, uintptr(unsafe.Pointer(info)), globalScope, 0, deviceKey, syscall.KEY_READ)
	if syscall.Handle(key) == syscall.InvalidHandle {
		return nil
	}
	defer syscall.RegCloseKey(syscall.Handle(key))
	var classes []guid
	for _, valueName := range []string{"DeviceInterfaceGUIDs", "DeviceInterfaceGUID"} {
		name, _ := syscall.UTF16PtrFromString(valueName)
		buffer := make([]uint16, 512)
		size := uint32(len(buffer) * 2)
		var kind uint32
		if syscall.RegQueryValueEx(syscall.Handle(key), name, nil, &kind, (*byte)(unsafe.Pointer(&buffer[0])), &size) != nil ||
			kind != syscall.REG_SZ && kind != syscall.REG_MULTI_SZ {
			continue
		}
		for rest := buffer[:size/2]; len(rest) > 0 && rest[0] != 0; {
			text := syscall.UTF16ToString(rest)
			if class, ok := parseGuid(text); ok {
				classes = append(classes, class)
			}
			rest = rest[min(len(rest), len(text)+1):]
		}
	}
	return classes
}

func parseGuid(text string) (guid, bool) {
	var id guid
	d := &id.data4
	count, _ := fmt.Sscanf(text, "{%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}",
		&id.data1, &id.data2, &id.data3, &d[0], &d[1], &d[2], &d[3], &d[4], &d[5], &d[6], &d[7])
	return id, count == 11
}

// listInterfaces returns the paths of all present interfaces of a class, or only those of one device.
func listInterfaces(class *guid, instance string) ([]string, error) {
	var only *uint16
	if instance != "" {
		var err error
		if only, err = syscall.UTF16PtrFromString(instance); err != nil {
			return nil, err
		}
	}
	list, _, err := getClassDevs.Call(uintptr(unsafe.Pointer(class)), uintptr(unsafe.Pointer(only)), 0, onlyPresent|withInterface)
	if syscall.Handle(list) == syscall.InvalidHandle {
		return nil, err
	}
	defer destroyList.Call(list)
	var paths []string
	for index := uintptr(0); ; index++ {
		info := interfaceInfo{}
		info.size = uint32(unsafe.Sizeof(info))
		if ok, _, _ := enumInterfaces.Call(list, 0, uintptr(unsafe.Pointer(class)), index, uintptr(unsafe.Pointer(&info))); ok == 0 {
			return paths, nil
		}
		buffer := make([]uint16, 1024)
		*(*uint32)(unsafe.Pointer(&buffer[0])) = detailSize
		ok, _, _ := getInterfaceDetail.Call(list, uintptr(unsafe.Pointer(&info)), uintptr(unsafe.Pointer(&buffer[0])), uintptr(len(buffer)*2), 0, 0)
		if ok != 0 {
			paths = append(paths, syscall.UTF16ToString(buffer[2:]))
		}
	}
}

func openPath(path string, access uint32) (syscall.Handle, error) {
	name, err := syscall.UTF16PtrFromString(path)
	if err != nil {
		return syscall.InvalidHandle, err
	}
	handle, err := syscall.CreateFile(name, access, syscall.FILE_SHARE_READ|syscall.FILE_SHARE_WRITE, nil, syscall.OPEN_EXISTING, overlappedFlag, 0)
	if err != nil {
		err = fmt.Errorf("the probe is in use by another program. Close it, or plug the probe in again (%w)", err)
	}
	return handle, err
}

// ---------------------------------------------------------------- WinUSB

type bulkPort struct {
	file    syscall.Handle
	usb     uintptr
	out, in uint8
	size    int
}

type pipeInfo struct {
	kind       uint32
	id         uint8
	packetSize uint16
	interval   uint8
}

func initializeUsb(path string) (syscall.Handle, uintptr, error) {
	file, err := openPath(path, syscall.GENERIC_READ|syscall.GENERIC_WRITE)
	if err != nil {
		return file, 0, err
	}
	var usb uintptr
	if ok, _, err := usbInitialize.Call(uintptr(file), uintptr(unsafe.Pointer(&usb))); ok == 0 {
		_ = syscall.CloseHandle(file)
		return file, 0, fmt.Errorf("Windows does not open the probe: %w", err)
	}
	return file, usb, nil
}

// interfaceDescriptor returns the 9 bytes that describe the first interface.
func interfaceDescriptor(usb uintptr) ([9]byte, bool) {
	var descriptor [9]byte
	ok, _, _ := usbQueryIface.Call(usb, 0, uintptr(unsafe.Pointer(&descriptor[0])))
	return descriptor, ok != 0
}

// bulkInterfaceName returns the name of an interface, which says if it is a CMSIS-DAP probe.
func bulkInterfaceName(path string) string {
	file, usb, err := initializeUsb(path)
	if err != nil {
		return ""
	}
	defer syscall.CloseHandle(file)
	defer usbFree.Call(usb)
	descriptor, ok := interfaceDescriptor(usb)
	if !ok || descriptor[8] == 0 {
		return ""
	}
	buffer := make([]uint16, 128)
	var size uint32
	ok2, _, _ := usbGetDescriptor.Call(usb, stringType, uintptr(descriptor[8]), englishLanguage,
		uintptr(unsafe.Pointer(&buffer[0])), uintptr(len(buffer)*2), uintptr(unsafe.Pointer(&size)))
	if ok2 == 0 || size < 4 {
		return ""
	}
	return syscall.UTF16ToString(buffer[1 : size/2])
}

func openBulk(path string) (usbPort, error) {
	file, usb, err := initializeUsb(path)
	if err != nil {
		return nil, err
	}
	port := &bulkPort{file: file, usb: usb}
	descriptor, _ := interfaceDescriptor(usb)
	for index := uintptr(0); index < uintptr(descriptor[4]); index++ {
		var pipe pipeInfo
		if ok, _, _ := usbQueryPipe.Call(usb, 0, index, uintptr(unsafe.Pointer(&pipe))); ok == 0 || pipe.kind != pipeBulk {
			continue
		}
		// The first pipe of each direction is the one for commands. Others carry trace data.
		if pipe.id&directionIn != 0 && port.in == 0 {
			port.in = pipe.id
			port.size = int(pipe.packetSize)
		} else if pipe.id&directionIn == 0 && port.out == 0 {
			port.out = pipe.id
		}
	}
	if port.in == 0 || port.out == 0 || port.size == 0 {
		_ = port.close()
		return nil, errors.New("this probe has no usable connection")
	}
	port.setTimeout(port.out, 5*time.Second)
	_, _, _ = usbFlushPipe.Call(usb, uintptr(port.in))
	return port, nil
}

func (port *bulkPort) setTimeout(pipe uint8, timeout time.Duration) {
	value := uint32(timeout.Milliseconds())
	_, _, _ = usbSetPolicy.Call(port.usb, uintptr(pipe), pipeTimeout, unsafe.Sizeof(value), uintptr(unsafe.Pointer(&value)))
}

func (port *bulkPort) packetSize() int { return port.size }

func (port *bulkPort) write(packet []byte) error {
	var count uint32
	ok, _, err := usbWritePipe.Call(port.usb, uintptr(port.out), uintptr(unsafe.Pointer(&packet[0])), uintptr(len(packet)), uintptr(unsafe.Pointer(&count)), 0)
	if ok == 0 {
		return err
	}
	if int(count) != len(packet) {
		return errors.New("only a part was sent")
	}
	return nil
}

func (port *bulkPort) read(size int, timeout time.Duration) ([]byte, error) {
	port.setTimeout(port.in, timeout)
	// Whole packets, because Windows refuses a packet that is larger than the buffer.
	buffer := make([]byte, (size+port.size-1)/port.size*port.size)
	var count uint32
	ok, _, err := usbReadPipe.Call(port.usb, uintptr(port.in), uintptr(unsafe.Pointer(&buffer[0])), uintptr(len(buffer)), uintptr(unsafe.Pointer(&count)), 0)
	if ok == 0 {
		return nil, err
	}
	return buffer[:count], nil
}

func (port *bulkPort) close() error {
	_, _, _ = usbFree.Call(port.usb)
	return syscall.CloseHandle(port.file)
}

// ---------------------------------------------------------------- HID

type hidPort struct {
	file            syscall.Handle
	event           syscall.Handle
	inSize, outSize int
}

func listHidPaths() ([]string, error) {
	var class guid
	_, _, _ = hidGuid.Call(uintptr(unsafe.Pointer(&class)))
	return listInterfaces(&class, "")
}

func hidName(path string) string {
	file, err := openPath(path, 0) // enough for the name, and it does not disturb keyboards and mice
	if err != nil {
		return ""
	}
	defer syscall.CloseHandle(file)
	name := make([]uint16, 127)
	if ok, _, _ := hidProduct.Call(uintptr(file), uintptr(unsafe.Pointer(&name[0])), uintptr(len(name)*2)); ok&0xFF == 0 {
		return ""
	}
	return syscall.UTF16ToString(name)
}

func openHid(path string) (usbPort, error) {
	file, err := openPath(path, syscall.GENERIC_READ|syscall.GENERIC_WRITE)
	if err != nil {
		return nil, err
	}
	port := &hidPort{file: file}
	var data uintptr
	if ok, _, _ := hidPreparsed.Call(uintptr(file), uintptr(unsafe.Pointer(&data))); ok&0xFF != 0 {
		var caps [128]uint16 // HIDP_CAPS is smaller
		if status, _, _ := hidCaps.Call(data, uintptr(unsafe.Pointer(&caps[0]))); uint32(status) == hidpSuccess {
			port.inSize, port.outSize = int(caps[hidReportSizes/2]), int(caps[hidReportSizes/2+1])
		}
		_, _, _ = hidFreePreparsed.Call(data)
	}
	event, _, _ := createEvent.Call(0, 1, 0, 0)
	port.event = syscall.Handle(event)
	if port.inSize < 2 || port.outSize < 2 || event == 0 {
		_ = port.close()
		return nil, errors.New("this probe has no usable connection")
	}
	_, _, _ = hidFlushQueue.Call(uintptr(file)) // answers that another program did not wait for
	return port, nil
}

// finish waits for a read or write that was started.
func (port *hidPort) finish(started error, overlapped *syscall.Overlapped, timeout time.Duration) (int, error) {
	if started != nil && started != errorIOPending {
		return 0, started
	}
	result, err := syscall.WaitForSingleObject(port.event, uint32(timeout.Milliseconds()))
	if err != nil || result != syscall.WAIT_OBJECT_0 {
		_ = syscall.CancelIoEx(port.file, overlapped)
	}
	// This also waits until Windows does not need the buffer any more.
	var count uint32
	ok, _, err := getOverlappedResult.Call(uintptr(port.file), uintptr(unsafe.Pointer(overlapped)), uintptr(unsafe.Pointer(&count)), 1)
	if ok == 0 {
		return 0, err
	}
	return int(count), nil
}

func (port *hidPort) newOverlapped() *syscall.Overlapped {
	_, _, _ = resetEvent.Call(uintptr(port.event))
	return &syscall.Overlapped{HEvent: port.event}
}

func (port *hidPort) packetSize() int { return min(port.inSize, port.outSize) - 1 }

// Reports have their number in front, which is always 0 here, and a fixed size.
func (port *hidPort) write(packet []byte) error {
	if len(packet) > port.outSize-1 {
		return errors.New("the packet is too large")
	}
	report := make([]byte, port.outSize)
	copy(report[1:], packet)
	overlapped := port.newOverlapped()
	_, err := port.finish(syscall.WriteFile(port.file, report, nil, overlapped), overlapped, 5*time.Second)
	runtime.KeepAlive(report)
	return err
}

func (port *hidPort) read(size int, timeout time.Duration) ([]byte, error) {
	report := make([]byte, port.inSize)
	overlapped := port.newOverlapped()
	count, err := port.finish(syscall.ReadFile(port.file, report, nil, overlapped), overlapped, timeout)
	if err != nil {
		return nil, err
	}
	if count < 2 {
		return nil, errors.New("empty answer")
	}
	return report[1:count], nil
}

func (port *hidPort) close() error {
	if port.event != 0 {
		_ = syscall.CloseHandle(port.event)
	}
	return syscall.CloseHandle(port.file)
}
