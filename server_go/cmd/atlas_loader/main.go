package main

import (
	"fmt"
	"io"
	"os"

	"ariga.io/atlas-provider-gorm/gormschema"

	basemodel "server_go/internal/base/model"
)

func main() {
	stmts, err := gormschema.New("mysql").Load(
		// base
		&basemodel.SysUser{},
		&basemodel.SysRole{},
		&basemodel.SysMenu{},
		&basemodel.SysDept{},
		&basemodel.SysDictType{},
		&basemodel.SysDictData{},
		&basemodel.SysConfig{},
		&basemodel.SysPost{},
		&basemodel.SysNotice{},
		&basemodel.SysOperLog{},
		&basemodel.SysLoginLog{},
	)
	if err != nil {
		fmt.Fprintf(os.Stderr, "failed to load gorm schema: %v\n", err)
		os.Exit(1)
	}
	io.WriteString(os.Stdout, stmts)
}
