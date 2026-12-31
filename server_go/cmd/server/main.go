package main

import (
	"flag"
	"fmt"
	"os"

	"server_go/config"
	"server_go/internal/app"
)

func main() {
	envFlag := flag.String("env", "", "运行环境: development, production")
	devLogFlag := flag.Bool("dev-log", false, "落 dev.log（跨平台等价 DEV_LOG=1，配合 air -- --dev-log）")
	flag.Parse()

	if *envFlag != "" {
		os.Setenv("APP_ENV", *envFlag)
	}
	if os.Getenv("MANUAL_DEV_PORT") == "check" {
		config.Load()
		fmt.Println(config.C.App.Port)
		return
	}
	if *devLogFlag {
		os.Setenv("DEV_LOG", "1")
	}

	a := app.New()
	a.Run()
}
