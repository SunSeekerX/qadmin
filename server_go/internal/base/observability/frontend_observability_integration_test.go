package observability

import (
	"context"
	"database/sql"
	_ "github.com/ClickHouse/clickhouse-go/v2"
	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	driver "github.com/go-sql-driver/mysql"
	gormmysql "gorm.io/driver/mysql"
	"gorm.io/gorm"
	"net"
	"net/http"
	"os"
	"server_go/internal/base/middleware"
	"server_go/internal/base/tenant"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"strings"
	"testing"
	"time"
)

// Only the task-owned local integration runner starts this fixture. Login/JWT are replaced,
// but real permission and (qadmin) platform-tenant guards remain in the request chain.
func TestFrontendObservabilityHTTPFixture(t *testing.T) {
	dsn := os.Getenv("FRONTEND_TEST_MYSQL_DSN")
	if dsn == "" {
		t.Skip("isolated frontend test environment required")
	}
	cfg, err := driver.ParseDSN(dsn)
	if err != nil {
		t.Fatal(err)
	}
	host, _, err := net.SplitHostPort(cfg.Addr)
	if err != nil || host != "127.0.0.1" || !strings.HasPrefix(cfg.DBName, "frontend_fixture_") {
		t.Fatal("requires task-owned loopback database")
	}
	db, err := gorm.Open(gormmysql.Open(dsn), &gorm.Config{})
	if err != nil {
		t.Fatal(err)
	}
	pool, _ := db.DB()
	defer pool.Close()
	rds.Client = redis.NewClient(&redis.Options{Addr: os.Getenv("FRONTEND_TEST_REDIS_ADDR")})
	defer rds.Client.Close()
	logger.Init("error", "development")
	ch, err := sql.Open("clickhouse", os.Getenv("FRONTEND_TEST_CH_DSN"))
	if err != nil {
		t.Fatal(err)
	}
	defer ch.Close()
	service := NewFrontendObservabilityService(db, ch)
	if os.Getenv("FRONTEND_FIXTURE_BACKGROUND") == "1" {
		service.Start()
		defer service.Shutdown()
	}
	frontendCORSService = service
	defer func() { frontendCORSService = nil }()
	h := &FrontendObservabilityHandler{Service: service}
	gin.SetMode(gin.ReleaseMode)
	router := gin.New()
	router.Use(gin.Recovery())
	router.Use(func(c *gin.Context) {
		if FrontendCORS(c) {
			return
		}
		c.Next()
	})
	router.POST("/monitor/frontend/events", h.Ingest)
	auth := router.Group("")
	auth.Use(func(c *gin.Context) {
		uid := 0
		tid := 0
		switch c.GetHeader("Authorization") {
		case "Bearer fixture-admin":
			uid = 42
		case "Bearer fixture-read":
			uid = 43
		case "Bearer fixture-none":
			uid = 44
		case "Bearer fixture-tenant":
			uid = 45
			tid = 9
		}
		if uid == 0 {
			c.AbortWithStatus(401)
			return
		}
		c.Set(middleware.CtxUserID, uid)
		c.Set(middleware.CtxTenantID, tid)
		tenant.SetTenantID(c, tid)
		c.Next()
	})
	auth.Use(tenant.TenantIgnore(), tenant.PlatformAdminGuard())
	read := middleware.RequiresPermissions([]string{"monitor:frontend:list"}, "OR")
	edit := middleware.RequiresPermissions([]string{"monitor:frontend:edit"}, "OR")
	auth.GET("/monitor/frontend/config", read, h.GetConfig)
	auth.PUT("/monitor/frontend/config", edit, h.SaveConfig)
	auth.GET("/monitor/frontend/events", read, h.Events)
	auth.GET("/monitor/frontend/summary", read, h.Summary)
	auth.GET("/monitor/frontend/alerts", read, h.AlertHistory)
	auth.POST("/fixture/maintain", edit, func(c *gin.Context) {
		if err := service.Maintain(c.Request.Context()); err != nil {
			c.JSON(500, gin.H{"error": err.Error()})
			return
		}
		c.JSON(200, gin.H{"code": 200})
	})
	auth.POST("/fixture/rebuild-error", edit, func(c *gin.Context) {
		failed, err := sql.Open("clickhouse", os.Getenv("FRONTEND_TEST_CH_DSN"))
		if err != nil {
			c.JSON(500, gin.H{"error": err.Error()})
			return
		}
		_ = failed.Close()
		original := service.CH
		service.CH = failed
		err = service.RebuildHour(c.Request.Context())
		service.CH = original
		if err == nil {
			c.JSON(500, gin.H{"error": "expected closed storage failure"})
			return
		}
		c.JSON(200, gin.H{"code": 200, "data": err.Error()})
	})
	stop := make(chan struct{}, 1)
	auth.POST("/fixture/stop", edit, func(c *gin.Context) { c.JSON(200, gin.H{"code": 200}); stop <- struct{}{} })
	listener, err := net.Listen("tcp", "127.0.0.1:"+os.Getenv("FRONTEND_TEST_GO_PORT"))
	if err != nil {
		t.Fatal(err)
	}
	server := &http.Server{Handler: router, ReadHeaderTimeout: 5 * time.Second}
	go server.Serve(listener)
	select {
	case <-stop:
	case <-time.After(10 * time.Minute):
		t.Error("fixture timeout")
	}
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	_ = server.Shutdown(ctx)
}
