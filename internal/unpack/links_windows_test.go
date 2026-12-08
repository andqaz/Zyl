// Проверяет доступность ресурсов framework при материализации ссылок на Windows
// независимо от наличия у тестовой учётной записи привилегии создания ссылок.
package unpack

import (
	"os"
	"testing"
)

func TestFrameworkWithoutSymlinkPrivilege(t *testing.T) {
	root, err := os.OpenRoot(t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	defer root.Close()
	if err = root.MkdirAll("Versions/A/Resources", 0755); err != nil {
		t.Fatal(err)
	}
	if err = root.WriteFile("Versions/A/Resources/Info.plist", []byte("payload"), 0644); err != nil {
		t.Fatal(err)
	}
	budget := 100
	if err = materializeLink(root, "Versions/A", "Versions/Current", &budget); err != nil {
		t.Fatal(err)
	}
	if err = materializeLink(root, "Versions/Current/Resources", "Resources", &budget); err != nil {
		t.Fatal(err)
	}
	data, err := root.ReadFile("Resources/Info.plist")
	if err != nil || string(data) != "payload" {
		t.Fatalf("resources: %q, %v", data, err)
	}
}
