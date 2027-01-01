package middleware

import (
	"bytes"
	"context"
	"database/sql"
	"database/sql/driver"
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"sync"
	"testing"
	"time"

	"github.com/DATA-DOG/go-sqlmock"
	"github.com/alicebob/miniredis/v2"
	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"

	"server_go/internal/base/rediskey"
	rds "server_go/pkg/redis"
	"server_go/pkg/uploadguard"
)

type capturedOperLog struct {
	OperName  string
	DeptName  string
	OperParam string
}

// TestOperationLog_NoContextRaceUnderConcurrency 验证 OperationLog 异步落库协程
// 在高并发 Gin Context 池复用下零 data race，且每个请求落库的 uid/query 与发起请求严格一一对应。
func TestOperationLog_NoContextRaceUnderConcurrency(t *testing.T) {
	gin.SetMode(gin.TestMode)

	mr, err := miniredis.Run()
	if err != nil {
		t.Fatalf("miniredis start: %v", err)
	}
	defer mr.Close()

	prevClient := rds.Client
	rds.Client = redis.NewClient(&redis.Options{Addr: mr.Addr()})
	defer func() {
		_ = rds.Client.Close()
		rds.Client = prevClient
	}()

	const workers = 48
	for i := 1; i <= workers; i++ {
		_ = mr.Set(rediskey.AdminName(i), fmt.Sprintf("user-%d", i))
		_ = mr.Set(rediskey.AdminDeptName(i), fmt.Sprintf("dept-%d", i))
	}

	sqlDB, mock, err := sqlmock.New()
	if err != nil {
		t.Fatalf("sqlmock: %v", err)
	}
	defer sqlDB.Close()

	// 允许并发无序写入
	mock.MatchExpectationsInOrder(false)
	capturedCh := make(chan capturedOperLog, workers)
	var mu sync.Mutex
	var captured []capturedOperLog

	// 使用自定义 callback 在 GORM Create 阶段拦截并同步采集写入参数，无需真实 MySQL 驱动或 CGO
	gormDB, err := gorm.Open(mysql.New(mysql.Config{
		Conn:                      sqlDB,
		SkipInitializeWithVersion: true,
	}), &gorm.Config{})
	if err != nil {
		t.Fatalf("gorm open: %v", err)
	}
	if err := gormDB.Callback().Create().Replace("gorm:create", func(tx *gorm.DB) {
		if tx.Statement == nil || tx.Statement.Dest == nil {
			return
		}
		raw, _ := json.Marshal(tx.Statement.Dest)
		var m map[string]interface{}
		_ = json.Unmarshal(raw, &m)
		rec := capturedOperLog{
			OperName:  fmt.Sprint(m["operName"]),
			DeptName:  fmt.Sprint(m["deptName"]),
			OperParam: fmt.Sprint(m["operParam"]),
		}
		mu.Lock()
		captured = append(captured, rec)
		mu.Unlock()
		capturedCh <- rec
	}); err != nil {
		t.Fatalf("replace gorm create callback: %v", err)
	}
	_ = sql.ErrNoRows
	_ = driver.ErrSkip

	r := gin.New()
	r.POST("/system/role", func(c *gin.Context) {
		var uid int
		_, _ = fmt.Sscanf(c.GetHeader("X-Test-UID"), "%d", &uid)
		c.Set(CtxUserID, uid)
		c.Next()
	}, OperationLog(gormDB, "角色管理", "2"), func(c *gin.Context) {
		c.JSON(http.StatusOK, gin.H{"code": 200, "msg": "ok"})
	})

	var wg sync.WaitGroup
	for i := 1; i <= workers; i++ {
		wg.Add(1)
		go func(id int) {
			defer wg.Done()
			req := httptest.NewRequest(
				http.MethodPost,
				fmt.Sprintf("/system/role?trace=req-%d", id),
				bytes.NewBufferString(fmt.Sprintf(`{"roleId":%d}`, id)),
			)
			req.Header.Set("Content-Type", "application/json")
			req.Header.Set("X-Test-UID", fmt.Sprintf("%d", id))
			w := httptest.NewRecorder()
			r.ServeHTTP(w, req)
			if w.Code != http.StatusOK {
				t.Errorf("worker %d status=%d", id, w.Code)
			}
		}(i)
	}
	wg.Wait()

	deadline := time.After(5 * time.Second)
	for i := 0; i < workers; i++ {
		select {
		case <-capturedCh:
		case <-deadline:
			t.Fatalf("timed out waiting for async operation logs: got %d/%d", i, workers)
		}
	}

	// 验证每条日志的 operName 与 query 参数严格对应同一 worker，无 Context 池交叉污染
	seen := make(map[string]bool, workers)
	mu.Lock()
	defer mu.Unlock()
	for _, rec := range captured {
		var id int
		if _, err := fmt.Sscanf(rec.OperName, "user-%d", &id); err != nil || id < 1 || id > workers {
			t.Fatalf("unexpected operName=%q (param=%s)", rec.OperName, rec.OperParam)
		}
		wantDept := fmt.Sprintf("dept-%d", id)
		if rec.DeptName != wantDept {
			t.Fatalf("uid=%d dept mismatch: got %q want %q", id, rec.DeptName, wantDept)
		}
		var param struct {
			Query string `json:"query"`
		}
		if err := json.Unmarshal([]byte(rec.OperParam), &param); err != nil {
			t.Fatalf("unmarshal operParam: %v", err)
		}
		wantQuery := fmt.Sprintf("trace=req-%d", id)
		if param.Query != wantQuery {
			t.Fatalf("uid=%d context cross-contamination! got query=%q want %q", id, param.Query, wantQuery)
		}
		seen[rec.OperName] = true
	}
	if len(seen) != workers {
		t.Fatalf("expected %d distinct workers logged, got %d", workers, len(seen))
	}
	_ = context.Background()
}

func TestRepeatSubmit_RejectsOversizedMultipart(t *testing.T) {
	gin.SetMode(gin.TestMode)

	r := gin.New()
	reached := false
	r.POST("/system/user/profile/avatar", func(c *gin.Context) {
		c.Set(CtxUserID, 1)
		c.Next()
	}, RepeatSubmit(5), func(c *gin.Context) {
		reached = true
		c.JSON(http.StatusOK, gin.H{"code": 200})
	})

	// 1. ContentLength 显式超限时直接 413 且中止
	req := httptest.NewRequest(http.MethodPost, "/system/user/profile/avatar", bytes.NewReader([]byte("--b--\r\n")))
	req.Header.Set("Content-Type", "multipart/form-data; boundary=b")
	req.ContentLength = uploadguard.MaxSingleBodySize + 1
	w := httptest.NewRecorder()
	r.ServeHTTP(w, req)
	if w.Code != http.StatusRequestEntityTooLarge || reached {
		t.Fatalf("expected 413 without reaching handler, got status=%d reached=%v", w.Code, reached)
	}
}
