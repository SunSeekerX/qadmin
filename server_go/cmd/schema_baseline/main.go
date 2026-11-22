// schema_baseline 编译跨语言共用的 init.sql 元数据，只写生成文件，不连接数据库。
package main

import (
	"encoding/json"
	"flag"
	"fmt"
	"os"
	"path/filepath"

	"server_go/internal/base/service"
)

func main() {
	fixture := flag.String("fixture", "", "从共享测试夹具编译基线投影（不连接数据库）")
	flag.Parse()
	if *fixture != "" {
		b, err := os.ReadFile(*fixture)
		if err != nil {
			fail(err)
		}
		var f struct{ SourceSQL string }
		if err = json.Unmarshal(b, &f); err != nil {
			fail(err)
		}
		b, err = service.CompileMySQLBaseline([]byte(f.SourceSQL))
		if err != nil {
			fail(err)
		}
		file := filepath.Join(filepath.Dir(*fixture), "mysql_schema_baseline.json")
		if err = os.WriteFile(file, b, 0o777); err != nil {
			fail(err)
		}
		fmt.Println("共享结构测试基线已生成:", file)
		return
	}
	dir := filepath.Join("..", "server_data", "shared", "mysql")
	if flag.NArg() > 0 {
		dir = flag.Arg(0)
	}
	content, err := os.ReadFile(filepath.Join(dir, "init.sql"))
	if err != nil {
		fail(err)
	}
	projection, err := service.CompileMySQLBaseline(content)
	if err != nil {
		fail(err)
	}
	file := filepath.Join(dir, "schema_baseline.json")
	if err = os.WriteFile(file, projection, 0o777); err != nil {
		fail(err)
	}
	fmt.Printf("init.sql 结构投影已生成: %s（不连接数据库）\n", file)
}
func fail(err error) { fmt.Fprintln(os.Stderr, "生成结构基线失败:", err); os.Exit(1) }
