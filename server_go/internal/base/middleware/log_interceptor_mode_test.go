package middleware

import (
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"github.com/gin-gonic/gin"
	"go.uber.org/zap"
	"go.uber.org/zap/zapcore"
	"go.uber.org/zap/zaptest/observer"

	"server_go/config"
	"server_go/pkg/logger"
)

func TestLogInterceptorCompactNoStackAndTerminalWidth(t *testing.T) {
	gin.SetMode(gin.TestMode)
	origLogCfg := config.C.Log
	origL := logger.L
	origInterceptorLog := logInterceptorLog
	t.Cleanup(func() {
		config.C.Log = origLogCfg
		logger.Init("info", "development")
		logger.L = origL
		logInterceptorLog = origInterceptorLog
	})

	logger.Init("debug", "development")
	core, recorded := observer.New(zapcore.DebugLevel)
	logger.L = zap.New(core, zap.AddStacktrace(zapcore.ErrorLevel)).Sugar()
	logInterceptorLog = logger.Named("LogInterceptor")

	config.C.Log.Mode = "compact"
	config.C.Log.HttpLogStyle = "bordered"

	const prefixSample = "[Go] 39980  - 2026-12-06 14:30:00  DEBUG [LogInterceptor] "

	router := gin.New()
	router.Use(LogInterceptor())
	router.GET("/api-go/fail500", func(c *gin.Context) {
		c.JSON(http.StatusInternalServerError, gin.H{"code": 500, "msg": "服务异常"})
	})
	longRoute := "/api-go/long/" + strings.Repeat("segment/", 12) + "cn"
	router.GET(longRoute, func(c *gin.Context) {
		c.Data(http.StatusOK, "application/json; charset=utf-8", []byte(`{"data":"`+strings.Repeat("中", 2000)+`"}`))
	})

	// 1) 500 响应不附多行堆栈且 <= 2 行
	rec1 := httptest.NewRecorder()
	router.ServeHTTP(rec1, httptest.NewRequest(http.MethodGet, "/api-go/fail500", nil))
	entries1 := recorded.TakeAll()
	if len(entries1) != 2 {
		t.Fatalf("expected 2 log lines for parameterless 500, got %d: %+v", len(entries1), entries1)
	}
	if entries1[0].Stack != "" {
		t.Fatalf("500 access log must not attach stacktrace, got:\n%s", entries1[0].Stack)
	}

	// 2) 超长路径 + 4096 字节中文切半不误判为二进制, 含 58 列前缀在 120 列终端严格 <= 3 条显示行
	rec2 := httptest.NewRecorder()
	router.ServeHTTP(rec2, httptest.NewRequest(http.MethodGet, longRoute+"?tab=all", nil))
	entries2 := recorded.TakeAll()
	if len(entries2) != 3 {
		t.Fatalf("expected 3 log lines, got %d: %+v", len(entries2), entries2)
	}
	if strings.Contains(entries2[2].Message, "<binary body") || !strings.Contains(entries2[2].Message, "中") {
		t.Fatalf("4096-byte truncated Chinese response misclassified as binary: %q", entries2[2].Message)
	}
	for i, e := range entries2 {
		if w := logger.DisplayWidth(prefixSample + e.Message); w > logger.BriefTerminalCols {
			t.Fatalf("line %d exceeded %d display cols (got %d): %q", i+1, logger.BriefTerminalCols, w, e.Message)
		}
	}
}
