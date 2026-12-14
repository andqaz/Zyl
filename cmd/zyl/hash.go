// Команда hash вычисляет контрольную сумму локального файла потоком.
// Ожидаемую сумму можно передать для проверки из внешнего сценария.
package main

import (
	"crypto/md5"
	"crypto/sha256"
	"crypto/sha512"
	"encoding/hex"
	"flag"
	"fmt"
	"hash"
	"hash/crc32"
	"io"
	"os"
	"strings"
)

func hashCommand(args []string) error {
	flags := flag.NewFlagSet("hash", flag.ContinueOnError)
	manifest := flags.String("manifest", "", "JSON с относительными именами файлов и SHA-256")
	create := flags.Bool("create-manifest", false, "записать список SHA-256 в stdout")
	compare := flags.String("compare", "", "полная сверка с JSON")
	algorithm := flags.String("algo", "sha256", "sha256, sha512, crc32, md5")
	if err := flags.Parse(args); err != nil {
		return err
	}
	if *create || *compare != "" {
		if flags.NArg() != 1 || *manifest != "" || (*create && *compare != "") || !strings.EqualFold(*algorithm, "sha256") {
			return fmt.Errorf("zyl hash [-create-manifest | -compare SHA256.json] КАТАЛОГ")
		}
		return manifestReport(os.Stdout, flags.Arg(0), *compare)
	}
	if *manifest != "" {
		if flags.NArg() != 1 || !strings.EqualFold(*algorithm, "sha256") {
			return fmt.Errorf("zyl hash -manifest SHA256.json КАТАЛОГ")
		}
		count, err := verifyManifest(*manifest, flags.Arg(0))
		if err != nil {
			return err
		}
		_, err = fmt.Printf("SHA-256 OK: %d\n", count)
		return err
	}
	if flags.NArg() < 1 || flags.NArg() > 2 {
		return fmt.Errorf("zyl hash [-algo sha256|sha512|crc32|md5] ФАЙЛ [СУММА]")
	}
	var digest hash.Hash
	switch strings.ToLower(*algorithm) {
	case "sha256":
		digest = sha256.New()
	case "sha512":
		digest = sha512.New()
	case "crc32":
		digest = crc32.NewIEEE()
	case "md5":
		digest = md5.New()
	default:
		return fmt.Errorf("неизвестный алгоритм %q", *algorithm)
	}
	file, err := os.Open(flags.Arg(0))
	if err != nil {
		return err
	}
	defer file.Close()
	if _, err := io.Copy(digest, file); err != nil {
		return err
	}
	sum := hex.EncodeToString(digest.Sum(nil))
	if flags.NArg() == 2 && !strings.EqualFold(flags.Arg(1), sum) {
		return fmt.Errorf("контрольная сумма не совпадает, получена %s", sum)
	}
	_, err = fmt.Println(sum)
	return err
}
