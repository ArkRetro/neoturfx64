//go:build !windows

package main

import (
	"bufio"
	"fmt"
	"os"
	"strings"
)

const interactive = false

func askFiles(have []string) []string {
	r := bufio.NewReader(os.Stdin)
	for len(have) < len(zipNames) {
		fmt.Print("Ruta del zip (" + zipNames[0].file + " o " + zipNames[1].file + "), vacío para terminar: ")
		s, _ := r.ReadString('\n')
		s = strings.Trim(strings.TrimSpace(s), "\"")
		if s == "" {
			break
		}
		have = append(have, s)
	}
	return have
}

func notify(ok bool, msg string) {}
