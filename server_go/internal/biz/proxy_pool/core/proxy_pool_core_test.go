package proxycore

import (
	"math"
	"testing"
	"time"
)

// ========== contextKey 派生 ==========

func TestDeriveContextKey(t *testing.T) {
	tests := []struct {
		url  string
		want string
	}{
		{"https://api.openai.com/v1/chat", "openai"},
		{"https://api.anthropic.com/v1/messages", "anthropic"},
		{"https://generativelanguage.googleapis.com/v1", "gemini"},
		{"https://codex.openai.com/v1", "codex"},
		{"https://unknown.example.com/api", "default"},
		{"not-a-url", "default"},
	}
	for _, tt := range tests {
		got := DeriveContextKey(tt.url)
		if got != tt.want {
			t.Errorf("DeriveContextKey(%q) = %q, want %q", tt.url, got, tt.want)
		}
	}
}

func TestValidateContextKey(t *testing.T) {
	if !ValidateContextKey("openai") {
		t.Error("expected valid")
	}
	if !ValidateContextKey("kiro_v2") {
		t.Error("expected valid")
	}
	if ValidateContextKey("") {
		t.Error("expected invalid for empty")
	}
	if ValidateContextKey("UPPER") {
		t.Error("expected invalid for uppercase")
	}
	if ValidateContextKey("a-b") {
		t.Error("expected invalid for hyphen")
	}
}

// ========== 熔断器 ==========

func TestCircuitBreaker_ClosedToOpen(t *testing.T) {
	cb := NewCircuitBreaker()
	// 5 次失败在窗口内触发 open
	for i := 0; i < 5; i++ {
		cb.RecordFailure()
	}
	if cb.State != CircuitOpen {
		t.Errorf("expected open, got %s", cb.State)
	}
}

func TestCircuitBreaker_WindowReset(t *testing.T) {
	cb := NewCircuitBreaker()
	cb.RecordFailure()
	cb.RecordFailure()
	// 模拟窗口过期
	cb.LastFailureTime = time.Now().UnixMilli() - 11_000
	cb.RecordFailure() // 应该重置计数
	if cb.FailureCount != 1 {
		t.Errorf("expected count reset to 1, got %d", cb.FailureCount)
	}
	if cb.State != CircuitClosed {
		t.Errorf("expected closed, got %s", cb.State)
	}
}

func TestCircuitBreaker_HalfOpen(t *testing.T) {
	cb := NewCircuitBreaker()
	for i := 0; i < 5; i++ {
		cb.RecordFailure()
	}
	// 模拟冷却期过
	cb.OpenedAt = time.Now().UnixMilli() - 31_000
	ok := cb.CheckHalfOpen()
	if !ok || cb.State != CircuitHalfOpen {
		t.Error("expected half_open")
	}
}

func TestCircuitBreaker_ProbeGate(t *testing.T) {
	cb := NewCircuitBreaker()
	cb.State = CircuitHalfOpen
	if !cb.TryAcquireProbe() {
		t.Error("first probe should succeed")
	}
	if cb.TryAcquireProbe() {
		t.Error("second probe should fail")
	}
}

func TestCircuitBreaker_HalfOpenSuccess(t *testing.T) {
	cb := NewCircuitBreaker()
	cb.State = CircuitHalfOpen
	cb.ProbeInFlight = true
	cb.RecordSuccess()
	if cb.State != CircuitClosed {
		t.Errorf("expected closed after success, got %s", cb.State)
	}
	if cb.ProbeInFlight {
		t.Error("probeInFlight should be cleared")
	}
}

func TestCircuitBreaker_HalfOpenFailure(t *testing.T) {
	cb := NewCircuitBreaker()
	cb.State = CircuitHalfOpen
	cb.RecordFailure()
	if cb.State != CircuitOpen {
		t.Errorf("expected open after half_open failure, got %s", cb.State)
	}
}

func TestCircuitBreaker_SerializeDeserialize(t *testing.T) {
	cb := NewCircuitBreaker()
	cb.State = CircuitHalfOpen
	cb.FailureCount = 3
	cb.ProbeInFlight = true
	data := cb.Serialize()
	cb2 := DeserializeCircuitBreaker(data)
	if cb2.State != CircuitHalfOpen || cb2.FailureCount != 3 || !cb2.ProbeInFlight {
		t.Error("deserialized state mismatch")
	}
}

// ========== 慢启动 ==========

func TestSlowStart_Factor(t *testing.T) {
	ss := NewSlowStart()
	if f := ss.GetFactor(); f != 1.0 {
		t.Errorf("inactive should return 1.0, got %f", f)
	}
	ss.Start()
	f := ss.GetFactor()
	if f < 0.1 || f > 0.3 {
		t.Errorf("just started should be near minFactor, got %f", f)
	}
	if !ss.IsActive() {
		t.Error("should be active")
	}
}

func TestSlowStart_Expired(t *testing.T) {
	ss := NewSlowStart()
	ss.StartTime = time.Now().UnixMilli() - 61_000
	ss.Active = true
	f := ss.GetFactor()
	if f != 1.0 {
		t.Errorf("expired should return 1.0, got %f", f)
	}
	if ss.Active {
		t.Error("should be deactivated")
	}
}

func TestSlowStart_SerializeDeserialize(t *testing.T) {
	ss := NewSlowStart()
	ss.Start()
	data := ss.Serialize()
	ss2 := DeserializeSlowStart(data)
	if !ss2.Active || ss2.StartTime != ss.StartTime {
		t.Error("deserialized state mismatch")
	}
}

// ========== 滑动窗口 ==========

func TestSlidingWindow_BasicStats(t *testing.T) {
	sw := NewSlidingWindow(60_000, 60)
	sw.Record(true, 100)
	sw.Record(true, 200)
	sw.Record(false, 300)

	stats := sw.GetStats()
	if stats.Requests != 3 {
		t.Errorf("expected 3 requests, got %d", stats.Requests)
	}
	if stats.Successes != 2 {
		t.Errorf("expected 2 successes, got %d", stats.Successes)
	}
	if stats.P99Latency != 300 {
		t.Errorf("expected p99=300, got %d", stats.P99Latency)
	}
	expectedRate := 2.0 / 3.0
	if math.Abs(stats.SuccessRate-expectedRate) > 0.01 {
		t.Errorf("expected rate ~%.2f, got %.2f", expectedRate, stats.SuccessRate)
	}
}

func TestSlidingWindow_EmptyStats(t *testing.T) {
	sw := NewSlidingWindow(60_000, 60)
	stats := sw.GetStats()
	if stats.Requests != 0 || stats.SuccessRate != 1.0 {
		t.Error("empty window should have 0 requests and 1.0 success rate")
	}
}

func TestSlidingWindow_SerializeDeserialize(t *testing.T) {
	sw := NewSlidingWindow(60_000, 60)
	sw.Record(true, 150)
	sw.Record(false, 250)
	data := sw.Serialize()
	sw2 := DeserializeSlidingWindow(data, 60_000)
	stats := sw2.GetStats()
	if stats.Requests != 2 {
		t.Errorf("expected 2 requests after deserialize, got %d", stats.Requests)
	}
}

// ========== 动态权重 ==========

func TestComputeHealthFactor(t *testing.T) {
	tests := []struct {
		rate float64
		want float64
	}{
		{1.0, 1.0}, {0.99, 1.0}, {0.96, 0.8}, {0.91, 0.7},
		{0.85, 0.5}, {0.60, 0.3}, {0.40, 0},
	}
	for _, tt := range tests {
		got := ComputeHealthFactor(tt.rate)
		if got != tt.want {
			t.Errorf("ComputeHealthFactor(%f) = %f, want %f", tt.rate, got, tt.want)
		}
	}
}

func TestComputeLatencyFactor(t *testing.T) {
	tests := []struct {
		p99  int64
		want float64
	}{
		{0, 1.0}, {100, 1.0}, {300, 0.8}, {800, 0.6}, {2000, 0.3}, {5000, 0.1},
	}
	for _, tt := range tests {
		got := ComputeLatencyFactor(tt.p99)
		if got != tt.want {
			t.Errorf("ComputeLatencyFactor(%d) = %f, want %f", tt.p99, got, tt.want)
		}
	}
}

func TestComputeDynamicWeight_Open(t *testing.T) {
	state := NewProxyRuntimeState(1, "openai")
	state.CircuitBreaker.State = CircuitOpen
	state.CircuitBreaker.OpenedAt = time.Now().UnixMilli() // 刚断开，不会转 half_open
	w := ComputeDynamicWeight(50, state)
	if w != 0 {
		t.Errorf("open circuit should give 0, got %d", w)
	}
}

func TestComputeDynamicWeight_HalfOpen(t *testing.T) {
	state := NewProxyRuntimeState(1, "openai")
	state.CircuitBreaker.State = CircuitHalfOpen
	w := ComputeDynamicWeight(50, state)
	if w != 1 {
		t.Errorf("half_open without probe should give 1, got %d", w)
	}
	state.CircuitBreaker.ProbeInFlight = true
	w = ComputeDynamicWeight(50, state)
	if w != 0 {
		t.Errorf("half_open with probe should give 0, got %d", w)
	}
}

func TestComputeDynamicWeight_NoData(t *testing.T) {
	state := NewProxyRuntimeState(1, "openai")
	w := ComputeDynamicWeight(30, state)
	if w != 30 {
		t.Errorf("no data should return baseWeight, got %d", w)
	}
}

// ========== AliasTable ==========

func TestAliasTable_Empty(t *testing.T) {
	at := NewAliasTable(nil)
	if at.Sample() != nil {
		t.Error("empty table should return nil")
	}
}

func TestAliasTable_SingleItem(t *testing.T) {
	items := []WeightedProxy{{ID: 1, Weight: 50}}
	at := NewAliasTable(items)
	for i := 0; i < 10; i++ {
		s := at.Sample()
		if s == nil || s.ID != 1 {
			t.Error("single item should always return that item")
		}
	}
}

func TestAliasTable_Distribution(t *testing.T) {
	items := []WeightedProxy{
		{ID: 1, Weight: 75},
		{ID: 2, Weight: 25},
	}
	at := NewAliasTable(items)
	counts := map[int]int{}
	n := 10000
	for i := 0; i < n; i++ {
		s := at.Sample()
		counts[s.ID]++
	}
	// ID=1 应该约 75%
	ratio := float64(counts[1]) / float64(n)
	if ratio < 0.65 || ratio > 0.85 {
		t.Errorf("expected ~75%% for ID=1, got %.1f%%", ratio*100)
	}
}

func TestAliasTable_ZeroWeights(t *testing.T) {
	items := []WeightedProxy{{ID: 1, Weight: 0}, {ID: 2, Weight: 0}}
	at := NewAliasTable(items)
	// 应该均匀分布
	s := at.Sample()
	if s == nil {
		t.Error("zero weights should still sample")
	}
}

// ========== ProxyRuntimeState ==========

func TestProxyRuntimeState_Record403(t *testing.T) {
	// transport-only 判据：业务错误(有状态码)=传输成功，无响应(statusCode==0)=传输失败（对齐 NestJS，已废弃 403/429 双倍计数）
	if !IsProxyTransportOk(false, 403) || !IsProxyTransportOk(false, 429) {
		t.Error("business errors (statusCode present) should be transport ok")
	}
	if IsProxyTransportOk(false, 0) {
		t.Error("no response (statusCode==0) should be transport failure")
	}
	// Record 只按裁决后的 transportOk 记录
	state := NewProxyRuntimeState(1, "openai")
	state.Record(true, 100, "")
	state.Record(true, 100, "")
	if state.CircuitBreaker.FailureCount != 0 {
		t.Errorf("transport-ok should not count as failure, got %d", state.CircuitBreaker.FailureCount)
	}
	state.Record(false, 100, "connect")
	if state.CircuitBreaker.FailureCount != 1 {
		t.Errorf("transport failure should count once, got %d", state.CircuitBreaker.FailureCount)
	}
}

func TestProxyRuntimeState_SerializeDeserialize(t *testing.T) {
	state := NewProxyRuntimeState(1, "openai")
	state.Record(true, 100, "")
	state.Record(false, 200, "connect")
	state.Weight = 42
	json := state.Serialize()
	state2, err := DeserializeRuntimeState(1, "openai", json)
	if err != nil {
		t.Fatalf("DeserializeRuntimeState failed: %v", err)
	}
	if state2.Weight != 42 {
		t.Errorf("expected weight 42, got %d", state2.Weight)
	}
	stats := state2.Window1m.GetStats()
	if stats.Requests != 2 {
		t.Errorf("expected 2 requests, got %d", stats.Requests)
	}
}

// ========== 路由表构建 ==========

func TestBuildRouteEntry_SortedByWeight(t *testing.T) {
	proxies := []WeightedProxy{
		{ID: 1, Weight: 10},
		{ID: 2, Weight: 50},
		{ID: 3, Weight: 30},
	}
	entry := BuildRouteEntry(proxies)
	if entry.Proxies[0].ID != 2 || entry.Proxies[1].ID != 3 || entry.Proxies[2].ID != 1 {
		t.Error("proxies should be sorted by weight descending")
	}
}

func TestBuildReadonlyProxy_NoState(t *testing.T) {
	config := &ProxyStaticConfig{ID: 1, BaseWeight: 30, IsHealthy: true, Tier: 2}
	r := BuildReadonlyProxy(config, nil)
	if r.Weight != 30 || r.CircuitState != CircuitClosed || r.SuccessRate != 1.0 {
		t.Error("no-state proxy should use defaults")
	}
}
