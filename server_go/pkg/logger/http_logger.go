package logger

import (
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"regexp"
	"strings"
	"time"

	"server_go/config"
)

// ========== 类型 ==========

type HttpLogRequest struct {
	Method  string
	URL     string
	Headers http.Header
	Body    []byte
}

type HttpLogResponse struct {
	Status     int
	Headers    http.Header
	Body       []byte
	DurationMs int64
}

// ========== 风格 ==========

type logStyle int

const (
	styleHttpie   logStyle = 1
	styleBordered logStyle = 2
)

func getActiveStyle() logStyle {
	s := config.C.Log.HttpLogStyle
	switch s {
	case "off":
		return 0
	case "httpie":
		return styleHttpie
	case "bordered":
		return styleBordered
	}
	if config.C.App.Env != "production" {
		return styleHttpie
	}
	return 0
}

func IsHttpLogEnabled() bool { return getActiveStyle() != 0 }

// ========== Body 格式化 ==========

func formatBody(body []byte) string {
	if len(body) == 0 {
		return ""
	}
	var obj interface{}
	if err := json.Unmarshal(body, &obj); err == nil {
		pretty, err := json.MarshalIndent(obj, "", "  ")
		if err == nil {
			return string(pretty)
		}
	}
	return string(body)
}

func truncateBody(formatted string) string {
	if isDev {
		return formatted
	}
	if len(formatted) <= 200 {
		return formatted
	}
	return formatted[:200] + "..."
}

// ========== 格式化 ==========

func formatHttpie(label string, req HttpLogRequest, res HttpLogResponse) string {
	var b strings.Builder
	separator := dim(strings.Repeat("─", 40))
	b.WriteString(fmt.Sprintf("%s %s\n", boldCyan("["+label+"]"), separator))

	// 请求行
	parsedURL, _ := url.Parse(req.URL)
	path := req.URL
	host := ""
	if parsedURL != nil {
		path = parsedURL.RequestURI()
		host = parsedURL.Host
	}
	b.WriteString(fmt.Sprintf("%s %s %s\n", ColorMethod(req.Method), path, dim("HTTP/1.1")))
	if host != "" {
		b.WriteString(ColorHeader("Host", host) + "\n")
	}

	for key, vals := range req.Headers {
		if strings.EqualFold(key, "host") {
			continue
		}
		b.WriteString(ColorHeader(key, strings.Join(vals, ", ")) + "\n")
	}

	reqBody := formatBody(req.Body)
	if reqBody != "" {
		b.WriteString("\n" + truncateBody(reqBody) + "\n")
	}

	b.WriteString("\n")

	// 响应行
	statusText := httpStatusText(res.Status)
	duration := ""
	if res.DurationMs > 0 {
		duration = fmt.Sprintf(" (%s)", ColorDuration(res.DurationMs))
	}
	b.WriteString(fmt.Sprintf("%s %s %s%s\n", dim("HTTP/1.1"), ColorStatus(res.Status), statusText, duration))

	for key, vals := range res.Headers {
		b.WriteString(ColorHeader(key, strings.Join(vals, ", ")) + "\n")
	}

	resBody := formatBody(res.Body)
	if resBody != "" {
		b.WriteString("\n" + truncateBody(resBody) + "\n")
	}

	return b.String()
}

// url 分色：协议/查询串暗淡，host 蓝色加粗，path 白色，一眼区分各段
func colorURL(rawURL string) string {
	u, err := url.Parse(rawURL)
	if err != nil || u.Host == "" {
		return blue(rawURL)
	}
	search := ""
	if u.RawQuery != "" {
		search = dim("?" + u.RawQuery)
	}
	return dim(u.Scheme+"://") + boldBlue(u.Host) + white(u.EscapedPath()) + search
}

// JSON 语法高亮：key 白色加粗、字符串绿色、数字黄色、布尔/null 品红
var (
	jsonKeyRe    = regexp.MustCompile(`"((?:[^"\\]|\\.)*)":`)
	jsonStrValRe = regexp.MustCompile(`: "((?:[^"\\]|\\.)*)"`)
	jsonNumRe    = regexp.MustCompile(`: (-?\d+(?:\.\d+)?)`)
	jsonBoolRe   = regexp.MustCompile(`: (true|false|null)\b`)
)

func colorizeJSON(text string) string {
	if !isDev {
		return text
	}
	text = jsonKeyRe.ReplaceAllString(text, ansiBold+ansiWhite+`"$1"`+ansiReset+":")
	text = jsonStrValRe.ReplaceAllString(text, ": "+ansiGreen+`"$1"`+ansiReset)
	text = jsonNumRe.ReplaceAllString(text, ": "+ansiYellow+"$1"+ansiReset)
	text = jsonBoolRe.ReplaceAllString(text, ": "+ansiMagenta+"$1"+ansiReset)
	return text
}

// 在框内追加 headers 分区（带 ▸ headers 标识），无 header 则跳过
func appendBorderedHeaders(b *strings.Builder, pipe string, headers http.Header) {
	if len(headers) == 0 {
		return
	}
	b.WriteString(fmt.Sprintf("%s %s\n", pipe, boldCyan("▸ headers")))
	for key, vals := range headers {
		b.WriteString(fmt.Sprintf("%s %s\n", pipe, ColorHeader(key, strings.Join(vals, ", "))))
	}
}

// 在框内追加 body 分区（带 ▸ body 标识 + JSON 高亮），无 body 则跳过。传入的 body 已截断
func appendBorderedBody(b *strings.Builder, pipe, body string) {
	if body == "" {
		return
	}
	b.WriteString(fmt.Sprintf("%s %s\n", pipe, boldGreen("▸ body")))
	for _, line := range strings.Split(colorizeJSON(body), "\n") {
		b.WriteString(fmt.Sprintf("%s %s\n", pipe, line))
	}
}

func formatBordered(label string, req HttpLogRequest, res HttpLogResponse) string {
	var b strings.Builder
	bar := dim(strings.Repeat("─", 40))
	pipe := dim("│")

	b.WriteString(fmt.Sprintf("%s %s %s %s\n", boldCyan("["+label+"]"), dim("┌─"), bold("REQUEST"), bar))
	b.WriteString(fmt.Sprintf("%s %s  %s %s\n", pipe, boldBlue("▸ url"), ColorMethod(req.Method), colorURL(req.URL)))
	appendBorderedHeaders(&b, pipe, req.Headers)
	appendBorderedBody(&b, pipe, truncateBody(formatBody(req.Body)))

	duration := ""
	if res.DurationMs > 0 {
		duration = fmt.Sprintf(" (%s)", ColorDuration(res.DurationMs))
	}
	b.WriteString(fmt.Sprintf("%s %s %s%s %s\n", dim("├─"), bold("RESPONSE"), ColorStatus(res.Status), duration, bar))
	appendBorderedHeaders(&b, pipe, res.Headers)
	appendBorderedBody(&b, pipe, truncateBody(formatBody(res.Body)))

	b.WriteString(fmt.Sprintf("%s%s\n", dim("└"), bar))
	return b.String()
}

func httpStatusText(status int) string {
	texts := map[int]string{
		200: "OK", 201: "Created", 204: "No Content",
		301: "Moved Permanently", 302: "Found", 304: "Not Modified",
		400: "Bad Request", 401: "Unauthorized", 403: "Forbidden", 404: "Not Found",
		408: "Request Timeout", 423: "Locked", 429: "Too Many Requests",
		500: "Internal Server Error", 502: "Bad Gateway", 503: "Service Unavailable", 504: "Gateway Timeout",
	}
	if t, ok := texts[status]; ok {
		return t
	}
	return ""
}

// ========== 核心导出 ==========

func formatCompact(label string, req HttpLogRequest, res HttpLogResponse) string {
	duration := ""
	if res.DurationMs > 0 {
		duration = fmt.Sprintf(" (%s)", ColorDuration(res.DurationMs))
	}
	return fmt.Sprintf("%s %s %s %s%s\n", boldCyan("["+label+"]"), ColorMethod(req.Method), req.URL, ColorStatus(res.Status), duration)
}

type LogOptions struct {
	Compact bool
}

func LogHttpExchange(req HttpLogRequest, res HttpLogResponse, label string, opts ...LogOptions) {
	style := getActiveStyle()
	if style == 0 {
		return
	}
	var compact bool
	if len(opts) > 0 {
		compact = opts[0].Compact
	}
	var formatted string
	switch {
	case compact:
		formatted = formatCompact(label, req, res)
	case style == styleHttpie:
		formatted = formatHttpie(label, req, res)
	default:
		formatted = formatBordered(label, req, res)
	}
	if L != nil {
		Named("HTTP").Debug(strings.TrimRight(formatted, "\n"))
		return
	}
	Bootstrapf("HTTP", "DEBUG", "%s", strings.TrimRight(formatted, "\n"))
}

// ========== LoggingRoundTripper ==========

type LoggingRoundTripper struct {
	Inner   http.RoundTripper
	Label   string
	Compact bool
}

func NewLoggingTransport(inner http.RoundTripper, label string) *LoggingRoundTripper {
	if inner == nil {
		inner = http.DefaultTransport
	}
	return &LoggingRoundTripper{Inner: inner, Label: label}
}

// NewCompactLoggingTransport 压缩日志（仅一行: method url status duration）
// compact 模式不消费响应 body，零开销
func NewCompactLoggingTransport(inner http.RoundTripper, label string) *LoggingRoundTripper {
	if inner == nil {
		inner = http.DefaultTransport
	}
	return &LoggingRoundTripper{Inner: inner, Label: label, Compact: true}
}

// CloseIdleConnections 转发给内层 transport，供缓存的 client 在 config/指纹变更时回收旧空闲连接
// （否则 *http.Client.CloseIdleConnections 看到的是 LoggingRoundTripper，不会传到底层 *http.Transport）
func (t *LoggingRoundTripper) CloseIdleConnections() {
	if tr, ok := t.Inner.(interface{ CloseIdleConnections() }); ok {
		tr.CloseIdleConnections()
	}
}

func (t *LoggingRoundTripper) RoundTrip(req *http.Request) (*http.Response, error) {
	if !IsHttpLogEnabled() {
		return t.Inner.RoundTrip(req)
	}

	// compact 模式：不读 req/res body，零开销
	if t.Compact {
		start := time.Now()
		resp, err := t.Inner.RoundTrip(req)
		durationMs := time.Since(start).Milliseconds()
		status := 0
		if resp != nil {
			status = resp.StatusCode
		}
		LogHttpExchange(
			HttpLogRequest{Method: req.Method, URL: req.URL.String()},
			HttpLogResponse{Status: status, DurationMs: durationMs},
			t.Label,
			LogOptions{Compact: true},
		)
		return resp, err
	}

	// 捕获请求 body
	var reqBody []byte
	if req.Body != nil {
		bodyBytes, readErr := io.ReadAll(req.Body)
		if readErr != nil {
			reqBody = []byte(fmt.Sprintf("<read request body failed: %v>", readErr))
			req.Body = io.NopCloser(bytes.NewReader(nil))
		} else {
			reqBody = bodyBytes
			req.Body = io.NopCloser(bytes.NewReader(reqBody))
		}
	}

	start := time.Now()
	resp, err := t.Inner.RoundTrip(req)
	durationMs := time.Since(start).Milliseconds()

	if err != nil {
		LogHttpExchange(
			HttpLogRequest{Method: req.Method, URL: req.URL.String(), Headers: req.Header, Body: reqBody},
			HttpLogResponse{Status: 0, DurationMs: durationMs},
			t.Label,
		)
		return resp, err
	}

	// 捕获响应 body（clone），二进制响应不记录原始内容
	var resBody []byte
	if resp.Body != nil {
		ct := resp.Header.Get("Content-Type")
		if isBinaryContentType(ct) {
			// 不读取二进制 body，只记录大小标记
			size := resp.ContentLength
			if size < 0 {
				size = 0
			}
			resBody = []byte(fmt.Sprintf("<binary %s %d bytes>", ct, size))
		} else {
			bodyBytes, readErr := io.ReadAll(resp.Body)
			if readErr != nil {
				resBody = []byte(fmt.Sprintf("<read response body failed: %v>", readErr))
				resp.Body = io.NopCloser(bytes.NewReader(nil))
			} else {
				resBody = bodyBytes
				resp.Body = io.NopCloser(bytes.NewReader(resBody))
			}
		}
	}

	LogHttpExchange(
		HttpLogRequest{Method: req.Method, URL: req.URL.String(), Headers: req.Header, Body: reqBody},
		HttpLogResponse{Status: resp.StatusCode, Headers: resp.Header, Body: resBody, DurationMs: durationMs},
		t.Label,
	)

	return resp, nil
}

func isBinaryContentType(ct string) bool {
	ct = strings.ToLower(ct)
	if strings.HasPrefix(ct, "image/") ||
		strings.HasPrefix(ct, "audio/") ||
		strings.HasPrefix(ct, "video/") ||
		strings.HasPrefix(ct, "application/octet-stream") ||
		strings.HasPrefix(ct, "application/vnd.amazon.eventstream") ||
		strings.HasPrefix(ct, "application/pdf") ||
		strings.HasPrefix(ct, "application/zip") {
		return true
	}
	return false
}
