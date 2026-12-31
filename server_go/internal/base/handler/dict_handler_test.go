package handler

import (
	"context"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"regexp"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/DATA-DOG/go-sqlmock"
	"github.com/alicebob/miniredis/v2"
	"github.com/gin-gonic/gin"
	goredis "github.com/go-redis/redis/v8"

	"server_go/internal/base/rediskey"
	svc "server_go/internal/base/service"
	rds "server_go/pkg/redis"
)

type redisCmdCounter struct {
	mu     sync.Mutex
	counts map[string]int
}

func (c *redisCmdCounter) BeforeProcess(ctx context.Context, cmd goredis.Cmder) (context.Context, error) {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.counts == nil {
		c.counts = map[string]int{}
	}
	c.counts[strings.ToLower(cmd.Name())]++
	return ctx, nil
}
func (c *redisCmdCounter) AfterProcess(ctx context.Context, cmd goredis.Cmder) error { return nil }
func (c *redisCmdCounter) BeforeProcessPipeline(ctx context.Context, cmds []goredis.Cmder) (context.Context, error) {
	return ctx, nil
}
func (c *redisCmdCounter) AfterProcessPipeline(ctx context.Context, cmds []goredis.Cmder) error {
	return nil
}
func (c *redisCmdCounter) get(name string) int {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.counts[strings.ToLower(name)]
}

func TestDictHandlerColdBackfillsOnceAndWarmHitDoesNotWriteOrRenewTTL(t *testing.T) {
	mr := miniredis.RunT(t)
	prevClient := rds.Client
	client := goredis.NewClient(&goredis.Options{Addr: mr.Addr()})
	counter := &redisCmdCounter{}
	client.AddHook(counter)
	rds.Client = client
	t.Cleanup(func() {
		rds.Client = prevClient
		_ = client.Close()
	})

	db, mock := newMockGormDB(t)
	dictSvc := svc.NewDictService(db)
	h := NewDictHandler(dictSvc)

	mock.ExpectQuery(regexp.QuoteMeta("FROM sys_dict_data AS d INNER JOIN sys_dict_type AS t ON t.dict_id = d.dict_type_dict_id AND t.status = '0' WHERE t.dict_type = ? AND d.status = '0' ORDER BY d.dict_sort")).
		WithArgs("sys_notice_type").
		WillReturnRows(sqlmock.NewRows([]string{"dict_data", "dict_sort", "dict_label", "dict_value", "status"}).
			AddRow(1, 1, "通知", "1", "0").
			AddRow(2, 2, "公告", "2", "0"))

	call := func() map[string]any {
		gin.SetMode(gin.TestMode)
		w := httptest.NewRecorder()
		c, _ := gin.CreateTestContext(w)
		c.Params = gin.Params{{Key: "dictType", Value: "sys_notice_type"}}
		c.Request = httptest.NewRequest(http.MethodGet, "/system/dict/data/type/sys_notice_type", nil)
		h.ListDataByType(c)
		if w.Code != http.StatusOK {
			t.Fatalf("status=%d want 200", w.Code)
		}
		var out map[string]any
		if err := json.Unmarshal(w.Body.Bytes(), &out); err != nil {
			t.Fatal(err)
		}
		return out
	}

	// 冷读：仅回填 Redis 一次，且带 24h TTL
	cold := call()
	if cold["code"] != float64(200) {
		t.Fatalf("cold resp=%v", cold)
	}
	if counter.get("get") != 1 || counter.get("eval") != 2 || counter.get("set") != 0 {
		t.Fatalf("cold read must fetch version then conditionally fill: %v", counter.counts)
	}
	cacheKey := rediskey.SysDict("sys_notice_type")
	if ttl := mr.TTL(cacheKey); ttl != rediskey.TTLDictCache {
		t.Fatalf("initial TTL=%v want %v", ttl, rediskey.TTLDictCache)
	}

	// 时间推进 10 小时后热读：不查 DB、不写 Redis、不续期 TTL
	mr.FastForward(10 * time.Hour)
	warm := call()
	if warm["code"] != float64(200) {
		t.Fatalf("warm resp=%v", warm)
	}
	if counter.get("get") != 2 || counter.get("eval") != 2 || counter.get("set") != 0 {
		t.Fatalf("warm read must only GET: %v", counter.counts)
	}
	if ttl := mr.TTL(cacheKey); ttl != 14*time.Hour {
		t.Fatalf("warm hit renewed TTL unexpectedly: got %v want 14h", ttl)
	}

	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}
