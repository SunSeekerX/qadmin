package main

import (
	"flag"
	"os"

	"server_go/internal/app"
)

func main() {
	envFlag := flag.String("env", "", "运行环境: development, production, production_hk, production_ai01")
	devLogFlag := flag.Bool("dev-log", false, "落 dev.log（跨平台等价 DEV_LOG=1，配合 air -- --dev-log）")
	flag.Parse()

	if *envFlag != "" {
		os.Setenv("APP_ENV", *envFlag)
	}
	if *devLogFlag {
		os.Setenv("DEV_LOG", "1")
	}

	a := app.New()
	a.Run()
}
