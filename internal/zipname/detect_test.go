// Проверяет результат автоматического чтения старых имён ZIP на разных языках.
// Использует байты центрального каталога без подсказки о кодовой странице.
package zipname

import (
	"archive/zip"
	"strconv"
	"testing"
)

func TestDetectLegacyNames(t *testing.T) {
	for _, tc := range []struct {
		page  uint
		names []string
	}{
		{866, []string{"Привет", "Документы", "Распаковка", "Тихая установка"}},
		{1251, []string{"Привет", "Документы", "Распаковка", "Тихая установка"}},
		{866, []string{"Фото"}},
		{1251, []string{"Архив"}},
		{20866, []string{"настройка", "вложения", "письмо"}},
		{932, []string{"日本語", "東京写真", "音楽資料", "報告書"}},
		{936, []string{"中文文档", "新建文件夹", "项目资料", "北京照片"}},
		{950, []string{"繁體中文", "相片集", "學習資料", "研究報告"}},
		{949, []string{"한국어", "문서파일", "서울사진", "음악자료"}},
		{1252, []string{"Résumé", "café", "élève", "répertoire"}},
		{850, []string{"Résumé", "café", "élève", "répertoire"}},
		{65001, []string{"Құжаттар", "資料", "Отчёт"}},
	} {
		t.Run(strconv.Itoa(int(tc.page)), func(t *testing.T) {
			var files []*zip.File
			for _, name := range tc.names {
				raw, err := codePages[tc.page].NewEncoder().String(name + ".txt")
				if err != nil {
					t.Fatal(err)
				}
				files = append(files, &zip.File{FileHeader: zip.FileHeader{Name: raw}})
			}
			cp := Detect(files)
			for i, f := range files {
				got, err := NameWithCodePage(&f.FileHeader, cp)
				if err != nil || got != tc.names[i]+".txt" {
					t.Errorf("CP%d: %q => %q (%v)", cp, tc.names[i], got, err)
				}
			}
		})
	}
}
