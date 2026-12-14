// Хранит открытые каталоги одной распаковки RAR при чередовании имён.
// Владелец закрывает общие os.Root только после окончания всех записей.
package unpack

import (
	"os"
	"sync"
)

// После заполнения таблицы новые дескрипторы принадлежат отдельным работникам.
// Так кэш не вытесняет каталог, в который ещё записывается файл.
type rarDirectories struct {
	mu   sync.Mutex
	dirs map[string]*os.Root
}

func (c *rarDirectories) open(root *os.Root, parent string) (*os.Root, bool, error) {
	const maxDirectories = 1024
	if c != nil {
		c.mu.Lock()
		dir := c.dirs[parent]
		c.mu.Unlock()
		if dir != nil {
			return dir, true, nil
		}
	}
	dir, err := root.OpenRoot(parent)
	if os.IsNotExist(err) {
		if err = root.MkdirAll(parent, 0755); err != nil {
			return nil, false, err
		}
		dir, err = root.OpenRoot(parent)
	}
	if err != nil || c == nil {
		return dir, false, err
	}
	c.mu.Lock()
	defer c.mu.Unlock()
	if prev := c.dirs[parent]; prev != nil {
		dir.Close()
		return prev, true, nil
	}
	if len(c.dirs) >= maxDirectories {
		return dir, false, nil
	}
	if c.dirs == nil {
		c.dirs = make(map[string]*os.Root)
	}
	c.dirs[parent] = dir
	return dir, true, nil
}

func (c *rarDirectories) close() {
	for _, d := range c.dirs {
		d.Close()
	}
	c.dirs = nil
}
