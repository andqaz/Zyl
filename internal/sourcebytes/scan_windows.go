// Быстрый подсчёт на Windows читает FILE_FULL_DIR_INFO непосредственно
// из каталога. Имена и FileInfo для обычных файлов для подсчёта не нужны.
package sourcebytes

import (
	"encoding/binary"
	"path/filepath"
	"sync"
	"syscall"

	"golang.org/x/sys/windows"
)

// 64 КиБ подходят также для перечисления каталога через SMB.
const directoryBatch = 64 << 10

var directoryBuffers = sync.Pool{New: func() any { return new([directoryBatch]byte) }}

func scanDir(path string) (int64, []string, error) {
	name, err := windows.UTF16PtrFromString(path)
	if err != nil {
		return 0, nil, err
	}
	// Для перечисления достаточно FILE_LIST_DIRECTORY. Запасной путь
	// os.Open также нормализует длинные пути для старых конфигураций Windows.
	handle, err := windows.CreateFile(name, windows.FILE_LIST_DIRECTORY,
		windows.FILE_SHARE_READ|windows.FILE_SHARE_WRITE|windows.FILE_SHARE_DELETE, nil,
		windows.OPEN_EXISTING, windows.FILE_FLAG_BACKUP_SEMANTICS, 0)
	if err != nil {
		return scanEntries(path)
	}
	defer windows.CloseHandle(handle)
	buffer := directoryBuffers.Get().(*[directoryBatch]byte)
	defer directoryBuffers.Put(buffer)
	class := uint32(windows.FileFullDirectoryRestartInfo)
	var total int64
	var dirs []string
	for {
		err = windows.GetFileInformationByHandleEx(handle, class, &buffer[0], directoryBatch)
		if err == windows.ERROR_NO_MORE_FILES || (err == windows.ERROR_FILE_NOT_FOUND && class == windows.FileFullDirectoryRestartInfo) {
			return total, dirs, nil
		}
		if err != nil {
			// Повторный обход с новым дескриптором также поддерживает драйверы,
			// у которых этот класс информации о каталоге недоступен.
			return scanEntries(path)
		}
		class = windows.FileFullDirectoryInfo
		var ok bool
		var size int64
		size, dirs, ok = countBatch(buffer[:], path, dirs)
		if !ok {
			return scanEntries(path)
		}
		total += size
	}
}

func countBatch(data []byte, path string, dirs []string) (int64, []string, bool) {
	// Смещения полей FILE_FULL_DIR_INFO одинаковы для x64 и ARM64.
	const (
		sizeOffset       = 40
		attributesOffset = 56
		nameLengthOffset = 60
		nameOffset       = 68
	)
	var total int64
	for len(data) >= nameOffset {
		next := int(binary.LittleEndian.Uint32(data))
		record := data
		if next != 0 {
			if next < nameOffset || next > len(data) {
				return 0, nil, false
			}
			record = data[:next]
		}
		length := int(binary.LittleEndian.Uint32(record[nameLengthOffset:]))
		if length <= 0 || length%2 != 0 || length > len(record)-nameOffset {
			return 0, nil, false
		}
		attrs := binary.LittleEndian.Uint32(record[attributesOffset:])
		if attrs&windows.FILE_ATTRIBUTE_REPARSE_POINT != 0 {
			// Семантика ссылок, junction и дедупликации определяется os.DirEntry.
			return 0, nil, false
		}
		if attrs&windows.FILE_ATTRIBUTE_DIRECTORY == 0 {
			total += int64(binary.LittleEndian.Uint64(record[sizeOffset:]))
		} else {
			name := record[nameOffset : nameOffset+length]
			isDot := length == 2 && binary.LittleEndian.Uint16(name) == '.'
			isDotDot := length == 4 && binary.LittleEndian.Uint16(name) == '.' && binary.LittleEndian.Uint16(name[2:]) == '.'
			if !isDot && !isDotDot {
				units := make([]uint16, length/2)
				for i := range units {
					units[i] = binary.LittleEndian.Uint16(name[2*i:])
				}
				dirs = append(dirs, filepath.Join(path, syscall.UTF16ToString(units)))
			}
		}
		if next == 0 {
			return total, dirs, true
		}
		data = data[next:]
	}
	return 0, nil, false
}
