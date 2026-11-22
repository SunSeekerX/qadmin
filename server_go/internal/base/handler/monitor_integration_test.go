package handler

import (
	"context"
	"database/sql"
	"encoding/json"
	"net/http/httptest"
	"os"
	"testing"
	"time"

	"github.com/gin-gonic/gin"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"
	"server_go/config"
	"server_go/internal/base/service"
	"server_go/pkg/logger"
)

// 显式开关；仅连接本机开发库，执行元数据与少量分页 SELECT，不启动应用或写数据库。
func TestMonitorReadOnlyIntegration(t *testing.T) {
	if os.Getenv("QADMIN_MONITOR_READONLY_INTEGRATION") != "1" {
		t.Skip("set QADMIN_MONITOR_READONLY_INTEGRATION=1 for local read-only checks")
	}
	t.Chdir("../../..")
	config.Load()
	cfg := config.C
	if cfg.App.Env != "development" || (cfg.DB.Host != "localhost" && cfg.DB.Host != "127.0.0.1") {
		t.Fatal("integration check is restricted to localhost development")
	}
	logger.Init("warn", "development")
	gin.SetMode(gin.ReleaseMode)
	db, err := gorm.Open(mysql.Open(cfg.DB.DSN()), &gorm.Config{})
	if err != nil {
		t.Fatal(err)
	}
	native, _ := db.DB()
	defer native.Close()
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	diff, err := service.NewDatabaseService(db).GetSchemaDiff(ctx)
	if err != nil {
		t.Fatal(err)
	}
	if diff["baseline"] != "init.sql" || diff["statements"] == nil {
		t.Fatalf("wrong schema response: %#v", diff)
	}
	t.Logf("MySQL metadata checked: %v suggested statements; no writes", diff["total"])
	if cfg.ClickHouse.DSN == "" {
		t.Fatal("local ClickHouse DSN is required for this explicit integration check")
	}
	ch, err := sql.Open("clickhouse", cfg.ClickHouse.DSN)
	if err != nil {
		t.Fatal(err)
	}
	defer ch.Close()
	if err = ch.PingContext(ctx); err != nil {
		t.Fatal(err)
	}
	svc := service.NewClickHouseService(ch, cfg.ClickHouse.DSN)
	h := &ClickHouseHandler{Service: svc}
	r := gin.New()
	r.GET("/tables", h.Tables)
	r.GET("/ddl", h.DdlContent)
	r.GET("/snapshot", h.Snapshot)
	r.GET("/diff", h.Diff)
	r.GET("/columns/:tableName", h.Columns)
	r.GET("/data/:tableName", h.Data)
	r.GET("/create/:tableName", h.CreateSQL)
	paths := []string{"/tables", "/ddl", "/snapshot", "/diff", "/columns/biz_proxy_request_log", "/data/biz_proxy_request_log?pageSize=2&orderByColumn=event_time&filterColumn=proxy_id&filterValue=0&filterMode=exact", "/create/biz_proxy_request_log"}
	for _, path := range paths {
		w := httptest.NewRecorder()
		req := httptest.NewRequest("GET", path, nil).WithContext(ctx)
		r.ServeHTTP(w, req)
		var result map[string]any
		if err := json.Unmarshal(w.Body.Bytes(), &result); err != nil {
			t.Fatalf("%s: %v", path, err)
		}
		if w.Code != 200 || result["code"] != float64(200) {
			t.Fatalf("%s: HTTP %d %s", path, w.Code, w.Body.String())
		}
		if result["data"] == nil {
			t.Fatalf("%s: missing data envelope", path)
		}
		t.Log(path, "OK")
	}
}
