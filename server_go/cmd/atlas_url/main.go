package main

import (
	"fmt"
	"net/url"
	"os"

	"github.com/spf13/viper"
)

func main() {
	env := "development"
	if len(os.Args) > 1 {
		env = os.Args[1]
	}

	v := viper.New()
	v.SetConfigName("config." + env)
	v.SetConfigType("yaml")
	v.AddConfigPath("./config")
	v.AddConfigPath(".")

	if err := v.ReadInConfig(); err != nil {
		fmt.Fprintf(os.Stderr, "failed to read config.%s.yaml: %v\n", env, err)
		os.Exit(1)
	}

	host := v.GetString("db.host")
	port := v.GetInt("db.port")
	user := v.GetString("db.user")
	password := v.GetString("db.password")
	database := v.GetString("db.database")

	u := &url.URL{
		Scheme: "mysql",
		User:   url.UserPassword(user, password),
		Host:   fmt.Sprintf("%s:%d", host, port),
		Path:   database,
	}
	fmt.Print(u.String())
}
