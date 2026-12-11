package main

import (
	"fmt"

	"github.com/skip2/go-qrcode"
)

func printQR(url string) {
	qr, err := qrcode.New(url, qrcode.Medium)
	if err != nil {
		fmt.Printf("\nScan this URL in the app's launcher:\n\n  %s\n\n", url)
		return
	}
	fmt.Println(qr.ToString(true))
	fmt.Printf("  %s\n\n", url)
}
