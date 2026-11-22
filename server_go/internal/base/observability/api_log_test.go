package observability

import (
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"github.com/gin-gonic/gin"

	"server_go/config"
	"server_go/pkg/reqtrace"
	"server_go/pkg/response"
)

func TestSharedLogRuntimeQueries(t *testing.T) {
	for _, runtime := range []string{"", "go", "nestjs"} {
		c, _ := gin.CreateTestContext(httptest.NewRecorder())
		c.Request = httptest.NewRequest(http.MethodGet, "/?runtime="+runtime, nil)
		if query, err := parseAccessListQuery(c); err != nil || query.Runtime != runtime {
			t.Fatalf("access runtime=%q: query=%+v err=%v", runtime, query, err)
		}
	}
	for _, runtime := range []string{"", "go", "nest", "browser"} {
		c, _ := gin.CreateTestContext(httptest.NewRecorder())
		c.Request = httptest.NewRequest(http.MethodGet, "/?runtime="+runtime, nil)
		if query, err := parseErrorListQuery(c); err != nil || query.Runtime != runtime {
			t.Fatalf("error runtime=%q: query=%+v err=%v", runtime, query, err)
		}
	}
	c, _ := gin.CreateTestContext(httptest.NewRecorder())
	c.Request = httptest.NewRequest(http.MethodGet, "/?runtime=unknown", nil)
	if _, err := parseAccessListQuery(c); err == nil {
		t.Fatal("access query accepted unknown runtime")
	}
	if _, err := parseErrorListQuery(c); err == nil {
		t.Fatal("error query accepted unknown runtime")
	}
}

// Exercise the real Gin middleware without opening a listener or connecting stores.
func TestAPILogMiddlewareCapturesFailuresAndScrubbedBodies(t *testing.T) {
	previousPrefix := config.C.App.APIPrefix
	config.C.App.APIPrefix = "/api-go"
	buffer := func() *chLogBuffer {
		return &chLogBuffer{maxRows: 5000, batchSize: 200, dropChunk: 100, wake: make(chan struct{}, 1)}
	}
	access := &apiAccessService{workerID: "fixture-worker", buffer: buffer()}
	policy, err := buildAPIAccessPolicy(apiAccessConfig{Enabled: true, ThresholdMs: 1, IgnoreStreams: true,
		Exemptions: []apiAccessExemption{{Method: "POST", Path: "/nodes/:id"}}})
	if err != nil {
		t.Fatal(err)
	}
	access.policy.Store(policy)
	errorService := &apiErrorService{buffer: buffer()}
	previousAccess, previousErrors := activeAccess.Swap(access), activeErrors.Swap(errorService)
	t.Cleanup(func() {
		activeAccess.Store(previousAccess)
		activeErrors.Store(previousErrors)
		config.C.App.APIPrefix = previousPrefix
	})
	router := gin.New()
	router.Use(reqtrace.Middleware())
	router.Use(AccessLogMiddleware())
	const rawBody = `{"password":"body-secret","detail":"retained","nested":{"accessToken":"nested-secret"}}`
	router.POST("/api-go/nodes/:nodeID", func(c *gin.Context) {
		body, readErr := io.ReadAll(c.Request.Body)
		if readErr != nil || string(body) != rawBody {
			t.Errorf("logging changed request body: %q, %v", body, readErr)
		}
		response.Ok(c, gin.H{"done": true})
	})
	router.GET("/api-go/business", func(c *gin.Context) { response.FailCode(c, 601, "business denied") })
	router.GET("/api-go/forbidden", func(c *gin.Context) { response.Forbidden(c, "permission denied") })
	router.GET("/api-go/stream", func(c *gin.Context) { c.Data(200, "text/event-stream", []byte("data: ok\n\n")) })
	router.GET("/api-go/failure", func(c *gin.Context) { response.Fail(c, "internal failure: original failure") })
	router.NoRoute(func(c *gin.Context) { c.JSON(404, gin.H{"code": 404, "msg": "missing route"}) })
	for _, path := range []string{"/nodes/7?token=query-secret&name=safe", "/business", "/forbidden", "/stream", "/missing", "/failure"} {
		method, body := http.MethodGet, ""
		if strings.HasPrefix(path, "/nodes/") {
			method, body = http.MethodPost, rawBody
		}
		req := httptest.NewRequest(method, "/api-go"+path, strings.NewReader(body))
		req.Header.Set("Content-Type", "application/json")
		req.Header.Set("X-Request-Id", "trace-fixture")
		req.Header.Set("X-Client-Request-Id", "client-fixture")
		router.ServeHTTP(httptest.NewRecorder(), req)
	}
	if len(access.buffer.rows) != 6 || len(errorService.buffer.rows) != 4 {
		t.Fatalf("access=%d errors=%d", len(access.buffer.rows), len(errorService.buffer.rows))
	}
	row := access.buffer.rows[0]
	params := row["request_params"].(string)
	if !strings.Contains(params, "retained") || strings.Contains(params, "body-secret") || strings.Contains(params, "nested-secret") || strings.Contains(row["query"].(string), "query-secret") {
		t.Fatalf("body/query scrubbing failed: %+v", row)
	}
	if row["route"] != "/nodes/:id" || row["exemption"] != "POST /nodes/:id" || row["runtime"] != "go" {
		t.Fatalf("route exemption failed: %+v", row)
	}
	if access.buffer.rows[3]["exemption"] != "stream" {
		t.Fatal("stream exemption missing")
	}
	for _, row := range errorService.buffer.rows {
		if row["runtime"] != "go" || row["trace_id"] != "trace-fixture" || row["client_request_id"] != "client-fixture" || row["fingerprint"] == "" {
			t.Fatalf("error identity/category missing: %+v", row)
		}
	}
	if errorService.buffer.rows[0]["business_code"] != int64(601) || errorService.buffer.rows[0]["error_type"] != "business_error" {
		t.Fatalf("HTTP 200 business failure missing: %+v", errorService.buffer.rows[0])
	}
	lastError := errorService.buffer.rows[3]
	if lastError["category"] != "application" || !strings.Contains(lastError["message"].(string), "original failure") || !strings.Contains(lastError["stack"].(string), "api_log_test.go") {
		t.Fatalf("original internal error/stack lost: %+v", lastError)
	}
}

func TestFrontendIngestBodyLimit(t *testing.T) {
	router := gin.New()
	handler := &apiErrorHandler{}
	router.POST("/events", handler.ingest)
	// Oversized unknown metadata/trailing padding must be rejected before Redis is reached.
	for _, chunked := range []bool{false, true} {
		for _, body := range []string{`{"events":[],"extra":"` + strings.Repeat("x", 513<<10) + `"}`, `{"events":[]}` + strings.Repeat(" ", 513<<10)} {
			req := httptest.NewRequest(http.MethodPost, "/events", strings.NewReader(body))
			req.Header.Set("Content-Type", "application/json")
			if chunked {
				req.ContentLength = -1
			}
			result := httptest.NewRecorder()
			router.ServeHTTP(result, req)
			if result.Code != http.StatusRequestEntityTooLarge || !strings.Contains(result.Body.String(), "请求体过大") {
				t.Fatalf("chunked=%v: %d %s", chunked, result.Code, result.Body.String())
			}
		}
	}
}
