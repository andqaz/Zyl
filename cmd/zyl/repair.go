// Команда восстановления ZIP. Использует тот же протокол прогресса,
// что и окно операций Windows, и сообщает число проверенных записей.
package main

import (
	"flag"
	"fmt"
	"zyl/internal/ziprepair"
)

func repairCommand(args []string) error {
	flags := flag.NewFlagSet("repair", flag.ContinueOnError)
	progress := flags.Bool("progress", false, "выводить прогресс восстановления")
	if err := flags.Parse(args); err != nil {
		return err
	}
	if flags.NArg() != 2 {
		return fmt.Errorf("zyl repair ИСХОДНЫЙ_ZIP НОВЫЙ_ZIP")
	}
	var report func(int)
	if *progress {
		report = func(n int) { fmt.Println("PROGRESS", n) }
	}
	result, err := ziprepair.Recover(flags.Arg(0), flags.Arg(1), report)
	if err == nil {
		fmt.Println("RECOVERED", result.Recovered, "SKIPPED", result.Skipped)
	}
	return err
}
