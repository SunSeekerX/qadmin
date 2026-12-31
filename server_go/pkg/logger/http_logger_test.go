package logger

import (
	"net/http"
	"strings"
	"testing"
	"unicode/utf8"

	"server_go/config"
)

func TestLogModeAndActiveStyleResolution(t *testing.T) {
	origEnv := config.C.App.Env
	origLog := config.C.Log
	t.Cleanup(func() {
		config.C.App.Env = origEnv
		config.C.Log = origLog
	})

	cases := []struct {
		name        string
		env         string
		mode        string
		style       string
		wantCompact bool
		wantStyle   string
	}{
		{"dev_compact_overrides_bordered", "development", "compact", "bordered", true, "compact"},
		{"dev_verbose_keeps_bordered", "development", "verbose", "bordered", false, "bordered"},
		{"dev_verbose_keeps_httpie", "development", "verbose", "httpie", false, "httpie"},
		{"dev_off_always_wins", "development", "compact", "off", true, "off"},
		{"dev_empty_mode_keeps_legacy_bordered", "development", "", "bordered", false, "bordered"},
		{"dev_empty_mode_compact_style", "development", "", "compact", true, "compact"},
		{"prod_empty_style_remains_off_even_compact", "production", "compact", "", true, "off"},
		{"prod_explicit_bordered_in_compact", "production", "compact", "bordered", true, "compact"},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			config.C.App.Env = tc.env
			config.C.Log.Mode = tc.mode
			config.C.Log.HttpLogStyle = tc.style
			if got := IsCompactMode(); got != tc.wantCompact {
				t.Fatalf("IsCompactMode() = %v, want %v", got, tc.wantCompact)
			}
			if got := ActiveHttpLogStyle(); got != tc.wantStyle {
				t.Fatalf("ActiveHttpLogStyle() = %q, want %q", got, tc.wantStyle)
			}
		})
	}
}

func TestFormatBriefStrictlyAtMostThreeLines(t *testing.T) {
	origDev := isDev
	SetDev(false)
	t.Cleanup(func() { SetDev(origDev) })

	// 1) 无 body -> 仅 1 行
	oneLine := formatBrief("TEST", HttpLogRequest{Method: http.MethodGet, URL: "https://api.example.com/health"}, HttpLogResponse{Status: 200, DurationMs: 12})
	if lines := strings.Split(strings.TrimSuffix(oneLine, "\n"), "\n"); len(lines) != 1 {
		t.Fatalf("expected 1 line without bodies, got %d: %q", len(lines), oneLine)
	}

	// 2) 多行 JSON 请求体与响应体 -> 严格 3 行
	reqBody := []byte("{\n  \"name\": \"qadmin\",\n  \"payload\": \"" + strings.Repeat("多行请求\n数据", 40) + "\"\n}")
	resBody := []byte("{\n  \"code\": 200,\n  \"msg\": \"" + strings.Repeat("响应内容\n", 60) + "\"\n}")
	threeLines := formatBrief(
		"UPSTREAM",
		HttpLogRequest{Method: http.MethodPost, URL: "https://api.example.com/v1/sync", Body: reqBody},
		HttpLogResponse{Status: 200, Body: resBody, DurationMs: 95},
	)
	lines := strings.Split(strings.TrimSuffix(threeLines, "\n"), "\n")
	if len(lines) != 3 {
		t.Fatalf("expected 3 lines, got %d:\n%s", len(lines), threeLines)
	}
	if !strings.Contains(lines[0], "[UPSTREAM]") || !strings.Contains(lines[0], "POST") || !strings.Contains(lines[0], "200") {
		t.Fatalf("unexpected header line: %q", lines[0])
	}
	if !strings.HasPrefix(lines[1], "  => ") || !strings.Contains(lines[1], "...") {
		t.Fatalf("expected clipped single-line request body, got: %q", lines[1])
	}
	if !strings.HasPrefix(lines[2], "  <= ") || !strings.Contains(lines[2], "...") {
		t.Fatalf("expected clipped single-line response body, got: %q", lines[2])
	}

	// 3) 二进制响应体安全占位
	binRes := formatBrief(
		"BIN",
		HttpLogRequest{Method: http.MethodGet, URL: "https://cdn.example.com/file.bin"},
		HttpLogResponse{Status: 200, Headers: http.Header{"Content-Type": []string{"application/octet-stream"}}, Body: []byte{0x89, 0x50, 0x4e, 0x47, 0x00, 0xff}},
	)
	binLines := strings.Split(strings.TrimSuffix(binRes, "\n"), "\n")
	if len(binLines) != 2 || !strings.Contains(binLines[1], "<binary application/octet-stream 6 bytes>") {
		t.Fatalf("expected safe binary placeholder in 2 lines, got:\n%s", binRes)
	}

	// 4) 压缩编码响应体不吐乱码
	encRes := formatBrief(
		"ENC",
		HttpLogRequest{Method: http.MethodGet, URL: "https://api.example.com/gz"},
		HttpLogResponse{Status: 200, Headers: http.Header{"Content-Encoding": []string{"gzip"}}, Body: []byte{0x1f, 0x8b, 0x08, 0x00}},
	)
	encLines := strings.Split(strings.TrimSuffix(encRes, "\n"), "\n")
	if len(encLines) != 2 || !strings.Contains(encLines[1], "<encoded body 4 bytes; content-encoding=gzip>") {
		t.Fatalf("expected encoded body placeholder in 2 lines, got:\n%s", encRes)
	}

	// 5) 120 列终端显示宽验证(含 logger 52 列首行前缀预算) + 中文按字节切半不误判二进制
	longURL := "https://api.example.com/v1/sync/" + strings.Repeat("segment/", 15) + "?token=abcdef123456"
	fullCN := []byte(`{"data":"` + strings.Repeat("后台中文响应", 500) + `"}`)
	cut := 4096
	for cut > 10 && utf8.Valid(fullCN[:cut]) {
		cut--
	}
	outLong := formatBrief("UPSTREAM",
		HttpLogRequest{Method: http.MethodPost, URL: longURL, Body: reqBody},
		HttpLogResponse{Status: 200, Body: fullCN[:cut], DurationMs: 95},
	)
	if strings.Contains(outLong, "<binary body") || !strings.Contains(outLong, "后台中文响应") {
		t.Fatalf("mid-rune truncated Chinese response misclassified or lost: %q", outLong)
	}
	outLines := strings.Split(strings.TrimSuffix(outLong, "\n"), "\n")
	if w := DisplayWidth(outLines[0]); w > BriefMessageCols("HTTP") {
		t.Fatalf("header exceeded %d cols (got %d): %q", BriefMessageCols("HTTP"), w, outLines[0])
	}
	for i := 1; i < len(outLines); i++ {
		if w := DisplayWidth(outLines[i]); w > BriefTerminalCols {
			t.Fatalf("line %d exceeded %d cols (got %d): %q", i+1, BriefTerminalCols, w, outLines[i])
		}
	}
}
