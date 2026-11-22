package observability

import (
	"strings"
	"testing"
)

// 用例逐条对齐 server/src/common/observability.spec.ts
func TestObservabilityFingerprintGroupsAcrossTraceAndIDs(t *testing.T) {
	fingerprint := func(path, message string) string {
		return observabilityFingerprint("backend", "api_error", "get", path, 500, 500, message, "Error\n at sameHandler")
	}
	if fingerprint("/api/nodes/12", "failed (trace: first)") != fingerprint("/nodes/99", "failed (trace: second)") {
		t.Fatal("同一错误跨 trace/ID/前缀应同指纹")
	}
	if fingerprint("/api/nodes/12", "failed") == fingerprint("/api/nodes/12", "different") {
		t.Fatal("不同消息应不同指纹")
	}
	if got := fingerprint("/x", "  padded"+string(rune(0x3000))); got != fingerprint("/x", "padded") {
		t.Fatal("首尾 Unicode 空白应裁掉")
	}
}

func TestObservabilityCategoryAndPath(t *testing.T) {
	cases := []struct {
		errorType    string
		status, code int
		message      string
		want         string
	}{
		{"api_error", 200, 601, "denied", "access"},
		{"api_error", 503, 503, "offline", "environment"},
		{"layout_warning", 0, 0, "ResizeObserver loop", "layout"},
		{"vue_error", 0, 0, "boom", "application"},
		{"network_error", 0, 0, "x", "environment"},
	}
	for _, item := range cases {
		if got := observabilityCategory(item.errorType, item.status, item.code, item.message); got != item.want {
			t.Fatalf("category(%v)=%s want %s", item, got, item.want)
		}
	}
	if got := observabilityPath("https://site.invalid/a?token=secret#fragment"); got != "/a" {
		t.Fatalf("path=%s", got)
	}
	if got := observabilityPath("/nodes/1?x=1"); got != "/nodes/1" {
		t.Fatalf("relative path=%s", got)
	}
}

func TestObservabilityEventHash(t *testing.T) {
	if observabilityEventHash(observabilityEvent{EventID: "same", SessionID: "one"}) != observabilityEventHash(observabilityEvent{EventID: "same", SessionID: "two"}) {
		t.Fatal("同 eventId 应去重")
	}
	if observabilityEventHash(observabilityEvent{SessionID: "one", ClientRequestID: "first"}) == observabilityEventHash(observabilityEvent{SessionID: "one", ClientRequestID: "second"}) {
		t.Fatal("不同请求应保留")
	}
	if observabilityEventHash(observabilityEvent{}) != "" {
		t.Fatal("无身份应为空")
	}
}

// 用例逐条对齐 server/src/common/api_access.spec.ts
func TestAPIAccessClassification(t *testing.T) {
	policy, err := buildAPIAccessPolicy(apiAccessConfig{Enabled: true, ThresholdMs: 10, Exemptions: []apiAccessExemption{
		{Method: "GET", Path: "/nodes/:nodeId/status"}, {Method: "*", Path: "/jobs/*/logs*"},
	}})
	if err != nil {
		t.Fatal(err)
	}
	if got := apiAccessPath("/custom-api/nodes/7/status?token=secret", "/custom-api"); got != "/nodes/7/status" {
		t.Fatalf("path=%s", got)
	}
	if slow, _ := policy.classify("GET", "/nodes/7/status", apiAccessMatchedRoute("/nodes/:nodeId/status"), 100, false); slow {
		t.Fatal("路由模板豁免失败")
	}
	if slow, _ := policy.classify("POST", "/jobs/7/logs/tail", "/jobs/:id/logs/tail", 100, false); slow {
		t.Fatal("通配豁免失败")
	}
	if slow, _ := policy.classify("POST", "/nodes/7/status", "/nodes/:id/status", 10, false); !slow {
		t.Fatal("达阈值应为慢")
	}
	if slow, _ := policy.classify("POST", "/nodes/7/status", "/nodes/:id/status", 9, false); slow {
		t.Fatal("未达阈值不应为慢")
	}
	if got := apiAccessMatchedRoute("/monitor/cache/getValue/:cacheName/*cacheKey"); got != "/monitor/cache/getValue/:id/*" {
		t.Fatalf("gin 通配路由=%s", got)
	}
}

func TestAPIAccessConfigOverrides(t *testing.T) {
	policy, err := buildAPIAccessPolicy(apiAccessConfig{Enabled: false, ThresholdMs: 1, Exemptions: []apiAccessExemption{}})
	if err != nil {
		t.Fatal(err)
	}
	if slow, _ := policy.classify("GET", "/slow", "/slow", 100, true); slow {
		t.Fatal("关闭时不标慢")
	}
	if _, err := buildAPIAccessPolicy(apiAccessConfig{ThresholdMs: 0, Exemptions: []apiAccessExemption{}}); err == nil {
		t.Fatal("阈值 0 应拒绝")
	}
	policy, _ = buildAPIAccessPolicy(apiAccessConfig{Enabled: true, ThresholdMs: 1, IgnoreStreams: true, Exemptions: []apiAccessExemption{}})
	if slow, exemption := policy.classify("GET", "/stream", "/stream", 100, true); slow || exemption != "stream" {
		t.Fatal("流式应豁免")
	}
}

func TestCapTextKeepsUTF8(t *testing.T) {
	if got := capText("节点状态", 7); got != "节点" {
		t.Fatalf("got %q", got)
	}
	if got := capText(strings.Repeat("节点", 100), 128); len(got) > 128 {
		t.Fatalf("len %d", len(got))
	}
}
