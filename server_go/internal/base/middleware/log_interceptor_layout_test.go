package middleware

import (
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"strings"
	"testing"

	"github.com/gin-gonic/gin"
	"server_go/config"
	"server_go/pkg/logger"
)

func TestLogInterceptorFullTraceAndBothBodies(t *testing.T) {
	gin.SetMode(gin.TestMode)
	previousConfig, previousLog := config.C, logInterceptorLog
	oldOut, oldErr := os.Stdout, os.Stderr
	read, write, err := os.Pipe()
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() {
		os.Stdout, os.Stderr = oldOut, oldErr
		config.C = previousConfig
		logger.Init(previousConfig.Log.Level, previousConfig.App.Env)
		logInterceptorLog = previousLog
		read.Close()
		write.Close()
	})
	t.Setenv("DEV_LOG", "0")
	t.Setenv("LOG_MODE", "compact")
	config.C.Log.Mode = "compact"
	config.C.App.APIPrefix = "/api-go"
	os.Stdout, os.Stderr = write, write
	logger.Init("debug", "development")
	logInterceptorLog = logger.Named("LogInterceptor")
	trace := strings.Repeat("t", 64)
	router := gin.New()
	router.Use(func(c *gin.Context) {
		c.Set("_traceId", trace)
		c.Header("X-Relay-Trace-Id", trace)
		c.Header("X-Request-Id", trace)
		c.Next()
	})
	router.Use(LogInterceptor())
	route := "/api-go/layout/" + strings.Repeat("segment/", 20)
	router.POST(route, func(c *gin.Context) {
		c.JSON(http.StatusInternalServerError, gin.H{"message": strings.Repeat("响应", 500)})
	})
	request := httptest.NewRequest(http.MethodPost, route, strings.NewReader("{\"note\":\""+strings.Repeat("请求", 500)+"\"}"))
	request.Header.Set("Content-Type", "application/json")
	request.RemoteAddr = "[2001:0db8:85a3:0000:0000:8a2e:0370:7334]:4321"
	recorder := httptest.NewRecorder()
	router.ServeHTTP(recorder, request)
	write.Close()
	raw, err := io.ReadAll(read)
	if err != nil {
		t.Fatal(err)
	}
	output := strings.ReplaceAll(string(raw), "\r\n", "\n")
	if !strings.Contains(output, "trace="+trace) || !strings.Contains(output, "=>") || !strings.Contains(output, "<=") {
		t.Fatalf("lost trace or body direction:\n%s", output)
	}
	lines := strings.Split(strings.TrimSpace(output), "\n")
	if len(lines) > 3 {
		t.Fatalf("request emitted %d lines:\n%s", len(lines), output)
	}
	for _, line := range lines {
		if width := logger.DisplayWidth(line); width > 120 {
			t.Fatalf("width=%d:\n%s", width, output)
		}
	}
}
