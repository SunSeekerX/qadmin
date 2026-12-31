package handler

import (
	"context"
	"database/sql"
	"encoding/json"
	"net/http/httptest"
	"os"
	"testing"
	"time"

	"github.com/DATA-DOG/go-sqlmock"
	"github.com/alicebob/miniredis/v2"
	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	gojwt "github.com/golang-jwt/jwt/v5"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"
	"server_go/config"
	"server_go/internal/base/middleware"
	"server_go/internal/base/rediskey"
	"server_go/internal/base/service"
	"server_go/pkg/jwt"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
)

func TestAdminHeartbeatAndDeviceRevocation(t *testing.T) {
	store := miniredis.RunT(t)
	client := redis.NewClient(&redis.Options{Addr: store.Addr()})
	prev, app := rds.Client, config.C.App
	rds.Client = client
	config.C.App = config.AppConfig{IsDemoEnv: true, AdminSessionIdlePeriod: 600, TokenPeriod: 1800}
	t.Cleanup(func() {
		rds.Client, config.C.App = prev, app
		client.Close()
	})
	conn, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { conn.Close() })
	db, err := gorm.Open(mysql.New(mysql.Config{Conn: conn, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true})
	if err != nil {
		t.Fatal(err)
	}
	for i := 0; i < 2; i++ {
		mock.ExpectQuery("SELECT tenant_id, status, del_flag FROM `sys_user`").WithArgs(7, 1).
			WillReturnRows(sqlmock.NewRows([]string{"tenant_id", "status", "del_flag"}).AddRow(4, "0", "0"))
	}
	const secret = "local-test-only"
	jwt.Init(secret)
	token, err := jwt.GenerateToken(7, 3, "a", 4)
	if err != nil {
		t.Fatal(err)
	}
	legacy, err := gojwt.NewWithClaims(gojwt.SigningMethodHS256, gojwt.MapClaims{
		"userId": 7, "tenantId": 4, "pv": 3, "exp": time.Now().Unix() + 3600,
	}).SignedString([]byte(secret))
	if err != nil {
		t.Fatal(err)
	}
	key, online := rediskey.AdminSessionToken(7, "a"), rediskey.AdminOnlineSession(7, "a")
	other := rediskey.AdminSessionToken(7, "b")
	store.Set(rediskey.AdminVersion(7), "3")
	store.Set(key, token)
	store.Set(online, `{"jwtToken":"`+token+`"}`)
	store.Set(other, "another-device")
	store.Set(rediskey.AdminPermissions(7), "[]")
	store.Set(rediskey.AdminName(7), "test")
	for _, k := range []string{key, online, other, rediskey.AdminPermissions(7)} {
		store.SetTTL(k, time.Minute)
	}
	store.SetTTL(rediskey.AdminName(7), time.Hour)
	store.SAdd(rediskey.AdminTokens(7), legacy)
	store.SetTTL(rediskey.AdminTokens(7), 24*time.Hour)
	router := gin.New()
	router.POST("/session/heartbeat", middleware.DemoEnvGuard(), middleware.JWTAuth(db), (&AuthHandler{}).SessionHeartbeat)
	beat := func(value string, want int) {
		t.Helper()
		req := httptest.NewRequest("POST", "/session/heartbeat", nil)
		req.Header.Set("Authorization", "Bearer "+value)
		w := httptest.NewRecorder()
		router.ServeHTTP(w, req)
		var result struct {
			Code int
			Data struct{ IdleExpireAt, MaxExpireAt int64 }
		}
		if err := json.Unmarshal(w.Body.Bytes(), &result); err != nil || result.Code != want {
			t.Fatalf("heartbeat: %s", w.Body.String())
		}
		if want == 200 {
			claims, _ := jwt.ParseToken(value)
			if result.Data.MaxExpireAt != claims.ExpiresAt.UnixMilli() || result.Data.IdleExpireAt > result.Data.MaxExpireAt ||
				result.Data.IdleExpireAt < time.Now().Add(598*time.Second).UnixMilli() {
				t.Fatalf("incorrect expiry: %s", w.Body.String())
			}
		}
	}
	beat(token, 200)
	beat(legacy, 200)
	if store.TTL(key) != 600*time.Second || store.TTL(online) != store.TTL(key) || store.TTL(rediskey.AdminPermissions(7)) != store.TTL(key) ||
		store.TTL(other) != time.Minute || store.TTL(rediskey.AdminName(7)) != time.Hour || store.TTL(rediskey.AdminTokens(7)) != 24*time.Hour {
		t.Fatal("sliding affected the wrong session or shared permissions")
	}
	onlineSvc := service.NewOnlineService(client)
	if err := onlineSvc.ForceLogout(online); err != nil {
		t.Fatal(err)
	}
	store.SAdd(rediskey.AdminTokens(7), token)
	beat(token, 401)
	if store.Exists(key) || store.Exists(online) || !store.Exists(other) {
		t.Fatal("unexpected single-device revocation")
	}
	if err := onlineSvc.ForceLogout("7"); err != nil || store.Exists(other) || store.Exists(rediskey.AdminTokens(7)) {
		t.Fatalf("missing online row must not preserve credentials: %v", err)
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}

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
