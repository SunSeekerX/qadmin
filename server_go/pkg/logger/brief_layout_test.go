package logger

import (
	"bytes"
	"go.uber.org/zap"
	"io"
	"net/http"
	"os"
	"runtime"
	"server_go/config"
	"server_go/pkg/logger/console"
	"strings"
	"testing"
	"time"

	"go.uber.org/zap/zapcore"
)

func TestDevelopmentConsoleLineEndings(t *testing.T) {
	t.Setenv("DEV_LOG", "")
	oldOut, oldErr, oldDev := os.Stdout, os.Stderr, isDev
	t.Cleanup(func() { os.Stdout, os.Stderr, isDev = oldOut, oldErr, oldDev })
	capture := func(dst **os.File) func() string {
		r, w, err := os.Pipe()
		if err != nil {
			t.Fatal(err)
		}
		t.Cleanup(func() { r.Close(); w.Close() })
		*dst = w
		return func() string {
			w.Close()
			data, err := io.ReadAll(r)
			if err != nil {
				t.Fatal(err)
			}
			return string(data)
		}
	}
	stdout, stderr := capture(&os.Stdout), capture(&os.Stderr)
	isDev = true
	if console.Writer(os.Stdout, "production") != os.Stdout {
		t.Fatal("production output must be unchanged")
	}
	banner := []byte("\nstart\r\nready\n\n")
	if n, err := console.Writer(os.Stdout, "development").Write(banner); err != nil || n != len(banner) {
		t.Fatalf("banner write: n=%d err=%v", n, err)
	}
	log := devLogger(zapcore.DebugLevel, "development")
	log.Info("first\nsecond\r\nthird")
	log.Error("failure\nreason")
	out, errOut := stdout(), stderr()
	eol := "\n"
	if runtime.GOOS == "windows" {
		eol = "\r\n"
	}
	if !strings.HasPrefix(out, eol+"start\r\nready"+eol+eol) || !strings.Contains(out, "first"+eol+"second\r\nthird") {
		t.Fatalf("unexpected stdout: %q", out)
	}
	if !strings.Contains(errOut, "failure"+eol+"reason") || !strings.Contains(errOut, "TestDevelopmentConsoleLineEndings") {
		t.Fatalf("missing error or stack: %q", errOut)
	}
	for _, text := range []string{out, errOut} {
		if !strings.HasSuffix(text, eol) || strings.Contains(text, "\r\r\n") ||
			(runtime.GOOS == "windows" && strings.Contains(strings.ReplaceAll(text, "\r\n", ""), "\n")) {
			t.Fatalf("invalid console line endings: %q", text)
		}
	}

	var file bytes.Buffer
	fileCore := zapcore.NewCore(newNestEncoder(), ansiStripSyncer{zapcore.AddSync(&file)}, zapcore.InfoLevel)
	zap.New(fileCore).Info("first\nsecond")
	if !strings.HasSuffix(file.String(), "first\nsecond\n") || strings.ContainsAny(file.String(), "\r\x1b") {
		t.Fatalf("file output changed: %q", file.String())
	}
}

func assertBriefRendered(t *testing.T, text string, maxLines int) {
	t.Helper()
	lines := strings.Split(strings.TrimSuffix(ansiRe.ReplaceAllString(text, ""), "\n"), "\n")
	if len(lines) > maxLines {
		t.Fatalf("rendered %d lines, want <= %d:\n%s", len(lines), maxLines, text)
	}
	for _, line := range lines {
		// Fixtures contain ASCII and Chinese; count independently of production DisplayWidth.
		width := 0
		for _, r := range line {
			if r >= 0x4E00 && r <= 0x9FFF {
				width += 2
			} else {
				width++
			}
		}
		if width > 120 {
			t.Fatalf("rendered width %d exceeds 120:\n%s", width, text)
		}
	}
}

func TestBriefRenderedPrefixAndFullTrace(t *testing.T) {
	oldPID, oldDev := pid, isDev
	isDev = false
	t.Cleanup(func() { pid, isDev = oldPID, oldDev })
	for _, testPID := range []int{7, 123456, 2147483647} {
		pid = testPID
		for _, traceSize := range []int{0, 11, 36, 64} {
			trace := strings.Repeat("a", traceSize)
			ip := "2001:0db8:85a3:0000:0000:8a2e:0370:7334"
			extra := " | 1800000ms | " + ip
			if trace != "" {
				extra += " | trace=" + trace
			}
			access := FormatBriefAccessMessage(500, "POST", "/api-go/"+strings.Repeat("segment/", 40), extra, BriefInterceptorAccessCols())
			var rendered strings.Builder
			encode := func(message string) {
				buf, err := newNestEncoder().EncodeEntry(zapcore.Entry{Time: time.Unix(0, 0), Level: zapcore.DebugLevel, LoggerName: "LogInterceptor", Message: message}, nil)
				if err != nil {
					t.Fatal(err)
				}
				rendered.WriteString(buf.String())
				buf.Free()
			}
			encode(access)
			for _, body := range FormatBriefBodyMessages(strings.Repeat("请求", 50), strings.Repeat("响应", 50), 3-strings.Count(access, "\n")-1, BriefInterceptorAccessCols()) {
				encode(body)
			}
			out := rendered.String()
			assertBriefRendered(t, out, 3)
			for _, retained := range []string{"500", "POST", "1800000ms", ip} {
				if !strings.Contains(out, retained) {
					t.Fatalf("missing %q:\n%s", retained, out)
				}
			}
			if trace != "" && !strings.Contains(out, "trace="+trace) {
				t.Fatalf("truncated trace:\n%s", out)
			}
		}
	}
}

func TestTrimIncompleteUTF8TailPreservesInvalidBytes(t *testing.T) {
	for _, invalid := range [][]byte{{'a', 0xff, 0xfe}, {'a', 0xe0, 0x80}, {'a', 0xed, 0xa0}, {'a', 0xf4, 0x90}} {
		if string(TrimIncompleteUTF8Tail(invalid)) != string(invalid) {
			t.Fatalf("invalid encoding was accepted: %x", invalid)
		}
	}
	for _, tail := range [][]byte{{0xe4}, {0xe4, 0xb8}, {0xf0, 0x9f, 0x98}} {
		if got := string(TrimIncompleteUTF8Tail(append([]byte("text"), tail...))); got != "text" {
			t.Fatalf("incomplete UTF-8: %q", got)
		}
	}
}

type briefProbeBody struct{ reads int }

func (b *briefProbeBody) Read(p []byte) (int, error) { b.reads++; return 0, io.EOF }
func (b *briefProbeBody) Close() error               { return nil }

type briefProbeTransport struct{ body *briefProbeBody }

func (t briefProbeTransport) RoundTrip(req *http.Request) (*http.Response, error) {
	return &http.Response{StatusCode: 200, Body: t.body, Header: http.Header{}}, nil
}

func TestExplicitCompactTransportClipsWithoutReadingBodies(t *testing.T) {
	oldEnv, oldStyle, oldDev, oldL := config.C.App.Env, config.C.Log.HttpLogStyle, isDev, L
	config.C.App.Env, config.C.Log.HttpLogStyle, isDev = "development", "bordered", false
	t.Setenv("LOG_MODE", "compact")
	oldMode := config.C.Log.Mode
	config.C.Log.Mode = "compact"
	t.Cleanup(func() { config.C.Log.Mode = oldMode })
	t.Cleanup(func() { config.C.App.Env, config.C.Log.HttpLogStyle, isDev, L = oldEnv, oldStyle, oldDev, oldL })
	var buffered bytes.Buffer
	L = zap.New(zapcore.NewCore(newNestEncoder(), zapcore.AddSync(&buffered), zapcore.DebugLevel)).Sugar()
	read, write, err := os.Pipe()
	if err != nil {
		t.Fatal(err)
	}
	oldStderr := os.Stderr
	os.Stderr = write
	t.Cleanup(func() { os.Stderr = oldStderr; read.Close(); write.Close() })
	reqBody, resBody := &briefProbeBody{}, &briefProbeBody{}
	req, err := http.NewRequest(http.MethodPost, "https://cdn.example.test/file?signature="+strings.Repeat("abcdef", 100), reqBody)
	if err != nil {
		t.Fatal(err)
	}
	transport := NewCompactLoggingTransport(briefProbeTransport{resBody}, "Download")
	response, err := transport.RoundTrip(req)
	if err != nil {
		t.Fatal(err)
	}
	if reqBody.reads != 0 || resBody.reads != 0 || response.Body != resBody {
		t.Fatal("logging consumed or replaced a body")
	}
	response.Body.Close()
	write.Close()
	raw, err := io.ReadAll(read)
	if err != nil {
		t.Fatal(err)
	}
	output := strings.ReplaceAll(string(raw)+buffered.String(), "\r\n", "\n")
	assertBriefRendered(t, output, 1)
	if !strings.Contains(output, "200") || !strings.Contains(output, "POST") {
		t.Fatalf("missing request status: %q", output)
	}
}
