package tenant

import (
	"encoding/json"
	"strings"
	"testing"
	"time"
	"unicode/utf8"
)

func TestParseExpire(t *testing.T) {
	t.Run("omitted", func(t *testing.T) {
		var body TenantBody
		if err := json.Unmarshal([]byte(`{"name":"t1"}`), &body); err != nil {
			t.Fatalf("unmarshal failed: %v", err)
		}
		set, val, err := parseExpire(body.ExpireTime)
		if err != nil || set || val != nil {
			t.Fatalf("expected (false, nil, nil), got (%v, %v, %v)", set, val, err)
		}
	})

	t.Run("explicit null clears", func(t *testing.T) {
		var body TenantBody
		if err := json.Unmarshal([]byte(`{"name":"t1","expireTime":null}`), &body); err != nil {
			t.Fatalf("unmarshal failed: %v", err)
		}
		set, val, err := parseExpire(body.ExpireTime)
		if err != nil || !set || val != nil {
			t.Fatalf("expected (true, nil, nil), got (%v, %v, %v)", set, val, err)
		}
	})

	t.Run("empty string clears", func(t *testing.T) {
		var body TenantBody
		if err := json.Unmarshal([]byte(`{"name":"t1","expireTime":"  "}`), &body); err != nil {
			t.Fatalf("unmarshal failed: %v", err)
		}
		set, val, err := parseExpire(body.ExpireTime)
		if err != nil || !set || val != nil {
			t.Fatalf("expected (true, nil, nil), got (%v, %v, %v)", set, val, err)
		}
	})

	t.Run("pure date uses end of biz day in UTC", func(t *testing.T) {
		var body TenantBody
		if err := json.Unmarshal([]byte(`{"name":"t1","expireTime":"2026-12-31"}`), &body); err != nil {
			t.Fatalf("unmarshal failed: %v", err)
		}
		set, val, err := parseExpire(body.ExpireTime)
		if err != nil || !set || val == nil {
			t.Fatalf("expected parsed time, got (%v, %v, %v)", set, val, err)
		}
		want := time.Date(2026, 12, 31, 15, 59, 59, 0, time.UTC)
		if !val.Equal(want) {
			t.Fatalf("expected %v, got %v", want, *val)
		}
	})

	t.Run("rfc3339 truncates to second UTC", func(t *testing.T) {
		var body TenantBody
		if err := json.Unmarshal([]byte(`{"name":"t1","expireTime":"2026-12-31T23:59:59.999+08:00"}`), &body); err != nil {
			t.Fatalf("unmarshal failed: %v", err)
		}
		set, val, err := parseExpire(body.ExpireTime)
		if err != nil || !set || val == nil {
			t.Fatalf("expected parsed time, got (%v, %v, %v)", set, val, err)
		}
		want := time.Date(2026, 12, 31, 15, 59, 59, 0, time.UTC)
		if !val.Equal(want) {
			t.Fatalf("expected %v, got %v", want, *val)
		}
	})

	t.Run("naive biz datetime converts to UTC", func(t *testing.T) {
		var body TenantBody
		if err := json.Unmarshal([]byte(`{"name":"t1","expireTime":"2026-12-31 23:59:59"}`), &body); err != nil {
			t.Fatalf("unmarshal failed: %v", err)
		}
		set, val, err := parseExpire(body.ExpireTime)
		if err != nil || !set || val == nil {
			t.Fatalf("expected parsed time, got (%v, %v, %v)", set, val, err)
		}
		want := time.Date(2026, 12, 31, 15, 59, 59, 0, time.UTC)
		if !val.Equal(want) {
			t.Fatalf("expected %v, got %v", want, *val)
		}
	})

	t.Run("invalid date returns error", func(t *testing.T) {
		for _, raw := range []string{`"not-a-date"`, `"2026-02-30"`, `"2026/12/31"`, `"2026-1-5"`} {
			var body TenantBody
			if err := json.Unmarshal([]byte(`{"name":"t1","expireTime":`+raw+`}`), &body); err != nil {
				t.Fatalf("unmarshal %s failed: %v", raw, err)
			}
			if _, _, err := parseExpire(body.ExpireTime); err == nil {
				t.Fatalf("expected validation error for %s", raw)
			}
		}
	})
}

func TestAppendDeletedWebsiteRemark(t *testing.T) {
	if got := appendDeletedWebsiteRemark("", "t1.example.com"); got != "[已删释放域名:t1.example.com]" {
		t.Fatalf("empty remark: got %q", got)
	}
	if got := appendDeletedWebsiteRemark("原备注", "t1.example.com"); got != "原备注 [已删释放域名:t1.example.com]" {
		t.Fatalf("existing remark: got %q", got)
	}
	longRemark := strings.Repeat("注", 250)
	got := appendDeletedWebsiteRemark(longRemark, "t1.example.com")
	if utf8.RuneCountInString(got) > tenantRemarkMaxRunes {
		t.Fatalf("exceeded max runes: %d", utf8.RuneCountInString(got))
	}
	if !strings.HasSuffix(got, " [已删释放域名:t1.example.com]") {
		t.Fatalf("lost archived website suffix: %q", got)
	}
}
