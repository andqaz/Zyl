//go:build !windows

// Создаёт ссылки относительно открытого корня после проверки имён всех записей.
package unpack

import "os"

func restorePlatformLinks(root *os.Root, links []archiveLink) error {
	for _, link := range links {
		if err := root.Symlink(link.target, link.name); err != nil {
			return err
		}
	}
	return nil
}
