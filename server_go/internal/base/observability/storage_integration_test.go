package observability

import (
	"context"
	"database/sql"
	"encoding/json"
	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	"github.com/google/uuid"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"
	"net/http/httptest"
	"os"
	"strings"
	"testing"
	"time"
)

// Uses only the separately created disposable databases, never the application config.
func TestIsolatedLogStorage(t *testing.T) {
	dsn := os.Getenv("OBSERVABILITY_TEST_CH_DSN")
	mysqlDSN := os.Getenv("OBSERVABILITY_TEST_MYSQL_DSN")
	redisAddress := os.Getenv("OBSERVABILITY_TEST_REDIS")
	if dsn == "" {
		t.Skip("isolated ClickHouse fixture not requested")
	}
	if !strings.Contains(dsn, "observability_test") || !strings.Contains(mysqlDSN, "observability_test") || redisAddress == "" {
		t.Fatal("isolated storage identities required")
	}
	ctx := context.Background()
	ch, err := sql.Open("clickhouse", dsn)
	if err != nil {
		t.Fatal(err)
	}
	defer ch.Close()
	storage = &logStorage{db: ch}
	db, err := gorm.Open(mysql.Open(mysqlDSN), &gorm.Config{})
	if err != nil {
		t.Fatal(err)
	}
	dbSQL, _ := db.DB()
	defer dbSQL.Close()
	client := redis.NewClient(&redis.Options{Addr: redisAddress})
	defer client.Close()
	access := newAPIAccessService(db, client, "fixture_go")
	defer access.close()
	cfg := apiAccessConfig{Enabled: true, ThresholdMs: 10, IgnoreStreams: true, Exemptions: []apiAccessExemption{{Method: "GET", Path: "/fixture/*"}}}
	if _, err = access.saveConfig(ctx, cfg); err != nil {
		t.Fatal(err)
	}
	if current, err := access.loadConfig(ctx); err != nil || current.ThresholdMs != 10 {
		t.Fatalf("shared config: %+v %v", current, err)
	}
	// Same timestamp and duration deliberately test tie breakers and a stable snapshot.
	when := time.Now().UTC().Add(-time.Second).Truncate(time.Millisecond)
	for i := 0; i < 7; i++ {
		access.buffer.push(map[string]any{"event_time": isoTime(when), "event_id": uuid.NewString(), "runtime": "go", "worker_id": "fixture_go", "method": "GET", "path": "/fixture/nodes", "route": "/fixture/:id", "query": "", "request_params": "{}", "user_id": 7, "status_code": 200, "duration_ms": int64(20), "threshold_ms": int64(10), "is_slow": 1, "exemption": "", "aborted": 0, "client_ip": "127.0.0.1", "user_agent": "fixture", "trace_id": "shared-trace", "client_request_id": "fixture-client"})
	}
	access.buffer.flush(5 * time.Second)
	for _, sort := range []string{"time", "duration"} {
		q := accessListQuery{Hours: 24, PageSize: 3, Sort: sort, Runtime: "go"}
		first, err := access.list(ctx, q)
		if err != nil {
			t.Fatal(err)
		}
		if first["total"] != int64(7) {
			t.Fatalf("access total=%+v", first)
		}
		rows := first["rows"].([]map[string]any)
		q.Cursor = first["nextCursor"].(string)
		q.EndTime = first["endTime"].(string)
		second, err := access.list(ctx, q)
		if err != nil {
			t.Fatal(err)
		}
		for _, row := range second["rows"].([]map[string]any) {
			for _, old := range rows {
				if row["event_id"] == old["event_id"] {
					t.Fatal("cursor returned duplicate row")
				}
			}
		}
	}
	first, err := access.list(ctx, accessListQuery{Hours: 24, PageSize: 100, Sort: "time", Runtime: "go"})
	if err != nil {
		t.Fatal(err)
	}
	row := first["rows"].([]map[string]any)[0]
	if err = access.deleteLogs(ctx, []accessSelectedEvent{{Timestamp: toInt64(row["timestamp"]), EventID: toText(row["event_id"])}}); err != nil {
		t.Fatal(err)
	}
	errors := newAPIErrorService(client)
	defer errors.close()
	c, _ := gin.CreateTestContext(httptest.NewRecorder())
	c.Request = httptest.NewRequest("POST", "/events", nil)
	raw := []byte(`{"eventId":"fixture-replay","type":"vue_error","message":"浏览器错误","status":0,"metadata":{"app":"admin"}}`)
	var event frontendErrorEvent
	if err = json.Unmarshal(raw, &event); err != nil {
		t.Fatal(err)
	}
	for i := 0; i < 2; i++ {
		ack, err := errors.recordFrontendEvents(ctx, []frontendErrorEvent{event}, c)
		if err != nil || len(ack["acceptedEventIds"].([]string)) != 1 {
			t.Fatalf("ack=%+v %v", ack, err)
		}
	}
	errors.buffer.flush(5 * time.Second)
	time.Sleep(10 * time.Millisecond)
	result, err := errors.query(ctx, errorListQuery{Hours: 24, Limit: 1, Sort: "time", Runtime: "browser"})
	if err != nil {
		t.Fatal(err)
	}
	if result["total"] != int64(1) {
		t.Fatalf("browser dedup: %+v", result)
	}
	e := result["rows"].([]map[string]any)[0]
	if e["category"] != "application" || len(toText(e["fingerprint"])) != 32 {
		t.Fatalf("category/fingerprint: %+v", e)
	}
	if err = errors.deleteLogs(ctx, []errorSelectedEvent{{Timestamp: toInt64(e["timestamp"]), EventID: toText(e["event_id"]), Fingerprint: toText(e["fingerprint"])}}); err != nil {
		t.Fatal(err)
	}
	if err = mutateLogs(ctx, "TRUNCATE TABLE mon_api_access_log", nil); err != nil {
		t.Fatal(err)
	}
	count, err := storage.query(ctx, "SELECT count() AS total FROM mon_api_access_log", nil)
	if err != nil || toInt64(count[0]["total"]) != 0 {
		t.Fatalf("clear=%+v %v", count, err)
	}
}
