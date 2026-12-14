// Определяет ограничения записи мелких файлов на том Windows.
// Запросы к локальному тому не требуют доступа к содержимому диска.
package workload

import (
	"encoding/binary"
	"strings"

	"golang.org/x/sys/windows"
)

const (
	standardLimit = 16
	rotatingLimit = 2
)

func init() {
	storageLimit = windowsStorageLimit
}

func windowsStorageLimit(dir string) int {
	path, err := windows.UTF16PtrFromString(dir)
	if err != nil {
		return standardLimit
	}
	var mount [windows.MAX_PATH + 1]uint16
	if windows.GetVolumePathName(path, &mount[0], uint32(len(mount))) != nil {
		return standardLimit
	}
	switch windows.GetDriveType(&mount[0]) {
	case windows.DRIVE_FIXED, windows.DRIVE_REMOVABLE:
	default:
		return standardLimit
	}
	var volume [windows.MAX_PATH + 1]uint16
	if windows.GetVolumeNameForVolumeMountPoint(&mount[0], &volume[0], uint32(len(volume))) != nil {
		return standardLimit
	}
	name, err := windows.UTF16PtrFromString(strings.TrimSuffix(windows.UTF16ToString(volume[:]), "\\"))
	if err != nil {
		return standardLimit
	}
	h, err := windows.CreateFile(name, 0, windows.FILE_SHARE_READ|windows.FILE_SHARE_WRITE, nil, windows.OPEN_EXISTING, 0, 0)
	if err != nil {
		return standardLimit
	}
	defer windows.CloseHandle(h)
	// Поля DEVICE_SEEK_PENALTY_DESCRIPTOR и STORAGE_DEVICE_DESCRIPTOR
	// имеют фиксированные смещения в WinIoCtl.h для x64 и ARM64.
	const seekPenalty, deviceProperty, busUSB = 7, 0, 7
	if seek := storageProperty(h, seekPenalty); len(seek) >= 9 && seek[8] != 0 {
		return rotatingLimit
	}
	if device := storageProperty(h, deviceProperty); len(device) >= 32 && binary.LittleEndian.Uint32(device[28:32]) == busUSB {
		return usbLimit
	}
	return standardLimit
}

func storageProperty(h windows.Handle, property byte) []byte {
	const queryStorageProperty = 0x002d1400
	query := [12]byte{property}
	var data [1024]byte
	var n uint32
	err := windows.DeviceIoControl(h, queryStorageProperty, &query[0], uint32(len(query)), &data[0], uint32(len(data)), &n, nil)
	if err != nil || n > uint32(len(data)) {
		return nil
	}
	return data[:n]
}
