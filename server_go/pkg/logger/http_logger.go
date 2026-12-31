package logger

import (
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"regexp"
	"strings"
	"time"
	"unicode/utf8"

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

// ========== 风格与模式 ==========

type logStyle int

const (
	styleOff      logStyle = 0
	styleHttpie   logStyle = 1
	styleBordered logStyle = 2
	styleCompact  logStyle = 3
)

const (
	BriefTerminalCols = 120
	BriefBodyMaxCols  = 115 // 第 2/3 行独立起行 "  => " / "  <= " 占 5 列, 5 + 115 = 120 列
)

func isProductionEnv() bool {
	return strings.HasPrefix(strings.ToLower(strings.TrimSpace(config.C.App.Env)), "production")
}

func normalizedLogMode() string {
	return strings.ToLower(strings.TrimSpace(config.C.Log.Mode))
}

func normalizedHttpLogStyle() string {
	return strings.ToLower(strings.TrimSpace(config.C.Log.HttpLogStyle))
}

// IsCompactMode 是否处于简约日志模式:
// 显式 log.mode=compact 启用;显式 log.mode=verbose 关闭;未设 log.mode 时仅 http_log_style=compact 视为简约,向下兼容既有配置与测试.
func IsCompactMode() bool {
	switch normalizedLogMode() {
	case "compact":
		return true
	case "verbose":
		return false
	default:
		return normalizedHttpLogStyle() == "compact"
	}
}

// ActiveLogMode 返回当前生效日志模式名称("compact" | "verbose").
func ActiveLogMode() string {
	if IsCompactMode() {
		return "compact"
	}
	return "verbose"
}

func getActiveStyle() logStyle {
	s := normalizedHttpLogStyle()
	if s == "off" {
		return styleOff
	}
	if s == "compact" {
		return styleCompact
	}
	// mode=compact 时: 只要非 off 且非"生产未显式配置 style",出站 HTTP 统一按简约模式(最多3行)输出
	if IsCompactMode() {
		if isProductionEnv() && s == "" {
			return styleOff
		}
		return styleCompact
	}
	switch s {
	case "httpie":
		return styleHttpie
	case "bordered":
		return styleBordered
	}
	if !isProductionEnv() {
		return styleHttpie
	}
	return styleOff
}

// ActiveHttpLogStyle 返回当前实际生效的出站 HTTP 日志风格("off" | "compact" | "bordered" | "httpie").
func ActiveHttpLogStyle() string {
	switch getActiveStyle() {
	case styleCompact:
		return "compact"
	case styleBordered:
		return "bordered"
	case styleHttpie:
		return "httpie"
	default:
		return "off"
	}
}

// LogModeSummary 供启动 Banner 展示当前生效的日志模式及切换提示.
func LogModeSummary() string {
	level := strings.TrimSpace(config.C.Log.Level)
	if level == "" {
		level = "info"
	}
	mode := ActiveLogMode()
	httpStyle := ActiveHttpLogStyle()
	rawStyle := normalizedHttpLogStyle()
	if mode == "compact" {
		hint := "改 log.mode=verbose 或 LOG_MODE=verbose 切详细"
		if rawStyle == "bordered" || rawStyle == "httpie" {
			return fmt.Sprintf("compact (level=%s, http=%s, 详细风格=%s; %s)", level, httpStyle, rawStyle, hint)
		}
		return fmt.Sprintf("compact (level=%s, http=%s; %s)", level, httpStyle, hint)
	}
	return fmt.Sprintf("verbose (level=%s, http=%s; 改 log.mode=compact 或 LOG_MODE=compact 切简约)", level, httpStyle)
}

func IsHttpLogEnabled() bool { return getActiveStyle() != styleOff }

// ========== Body 格式化 ==========

// TrimIncompleteUTF8Tail 裁掉按字节上限截断后末尾残留的 1~3 个不完整 UTF-8 多字节前缀,
// 避免合法中文 JSON/文本在固定字节边界被切半后整段误判为二进制.
func TrimIncompleteUTF8Tail(body []byte) []byte {
	n := len(body)
	if n == 0 || utf8.Valid(body) {
		return body
	}
	maxBack := 3
	if n < maxBack {
		maxBack = n
	}
	for back := 1; back <= maxBack; back++ {
		start := n - back
		if start == 0 {
			break
		}
		lead := body[start]
		var need int
		switch {
		case lead >= 0xC2 && lead <= 0xDF:
			need = 2
		case lead >= 0xE0 && lead <= 0xEF:
			need = 3
		case lead >= 0xF0 && lead <= 0xF4:
			need = 4
		default:
			continue
		}
		if back >= need || utf8.FullRune(body[start:]) {
			continue
		}
		contOK := true
		for i := start + 1; i < n; i++ {
			if body[i]&0xC0 != 0x80 {
				contOK = false
				break
			}
		}
		if contOK && utf8.Valid(body[:start]) {
			return body[:start]
		}
	}
	return body
}

func hasBinaryOrControlBytes(body []byte) bool {
	if !utf8.Valid(body) {
		return true
	}
	return bytes.IndexFunc(body, func(r rune) bool {
		return (r < 32 && r != '\n' && r != '\r' && r != '\t') || r == 127
	}) >= 0
}

func formatByteSize(n int) string {
	if n < 1024 {
		return fmt.Sprintf("%dB", n)
	}
	if n < 1024*1024 {
		return fmt.Sprintf("%.1fKB", float64(n)/1024)
	}
	return fmt.Sprintf("%.1fMB", float64(n)/(1024*1024))
}

func runeDisplayWidth(r rune) int {
	if r < 32 || r == 127 {
		return 0
	}
	if (r >= 0x0300 && r <= 0x036F) ||
		(r >= 0x1AB0 && r <= 0x1AFF) ||
		(r >= 0x1DC0 && r <= 0x1DFF) ||
		(r >= 0x200B && r <= 0x200F) ||
		(r >= 0x20D0 && r <= 0x20FF) ||
		(r >= 0xFE00 && r <= 0xFE0F) ||
		(r >= 0xFE20 && r <= 0xFE2F) {
		return 0
	}
	if (r >= 0x1100 && r <= 0x115F) ||
		r == 0x2329 || r == 0x232A ||
		(r >= 0x2E80 && r <= 0x303E) ||
		(r >= 0x3040 && r <= 0xA4CF) ||
		(r >= 0xAC00 && r <= 0xD7A3) ||
		(r >= 0xF900 && r <= 0xFAFF) ||
		(r >= 0xFE10 && r <= 0xFE19) ||
		(r >= 0xFE30 && r <= 0xFE6F) ||
		(r >= 0xFF00 && r <= 0xFF60) ||
		(r >= 0xFFE0 && r <= 0xFFE6) ||
		(r >= 0x2600 && r <= 0x27BF) ||
		(r >= 0x1F000 && r <= 0x1FAFF) ||
		(r >= 0x20000 && r <= 0x3FFFD) {
		return 2
	}
	return 1
}

// DisplayWidth 计算剥离 ANSI 颜色码后的终端显示列宽(东亚宽字符/Emoji 计 2 列).
func DisplayWidth(s string) int {
	plain := ansiRe.ReplaceAllString(s, "")
	w := 0
	for _, r := range plain {
		w += runeDisplayWidth(r)
	}
	return w
}

func compactJSON(body []byte) (string, bool) {
	var parsed interface{}
	if err := json.Unmarshal(body, &parsed); err != nil {
		return "", false
	}
	compact, err := json.Marshal(parsed)
	if err != nil {
		return "", false
	}
	return string(compact), true
}

// collapseSingleLine 压缩换行与连续空白为单空格,并剔除不可见控制符,确保严格单行输出.
func collapseSingleLine(s string) string {
	var b strings.Builder
	b.Grow(len(s))
	prevSpace := false
	for _, r := range s {
		if r == '\n' || r == '\r' || r == '\t' || r == ' ' {
			if !prevSpace && b.Len() > 0 {
				b.WriteByte(' ')
				prevSpace = true
			}
			continue
		}
		if r < 32 || r == 127 {
			continue
		}
		b.WriteRune(r)
		prevSpace = false
	}
	return strings.TrimSpace(b.String())
}

func truncateDisplayWidth(s string, maxCols int, suffix string) (string, bool) {
	if maxCols <= 0 {
		return s + suffix, false
	}
	totalW := DisplayWidth(s)
	suffixW := DisplayWidth(suffix)
	if totalW+suffixW <= maxCols {
		return s + suffix, false
	}
	const ell = "..."
	ellW := 3
	if maxCols <= ellW {
		var b strings.Builder
		used := 0
		for _, r := range s {
			rw := runeDisplayWidth(r)
			if used+rw > maxCols {
				break
			}
			b.WriteRune(r)
			used += rw
		}
		return b.String(), true
	}
	useSuffix := suffix
	if ellW+suffixW >= maxCols {
		useSuffix = ""
		suffixW = 0
	}
	budget := maxCols - ellW - suffixW
	var b strings.Builder
	used := 0
	for _, r := range s {
		rw := runeDisplayWidth(r)
		if used+rw > budget {
			break
		}
		b.WriteRune(r)
		used += rw
	}
	return b.String() + ell + useSuffix, true
}

func ClipBriefURL(rawURL string, maxCols int) string {
	clean := collapseSingleLine(rawURL)
	if maxCols <= 0 || DisplayWidth(clean) <= maxCols {
		return clean
	}
	if maxCols < 12 {
		clipped, _ := truncateDisplayWidth(clean, maxCols, "")
		return clipped
	}
	const ell = "..."
	avail := maxCols - len(ell)
	headBudget := (avail * 2) / 3
	tailBudget := avail - headBudget
	runes := []rune(clean)
	var head strings.Builder
	used := 0
	for _, r := range runes {
		rw := runeDisplayWidth(r)
		if used+rw > headBudget {
			break
		}
		head.WriteRune(r)
		used += rw
	}
	tailStart := len(runes)
	tailUsed := 0
	for i := len(runes) - 1; i >= 0; i-- {
		rw := runeDisplayWidth(runes[i])
		if tailUsed+rw > tailBudget {
			break
		}
		tailUsed += rw
		tailStart = i
	}
	return head.String() + ell + string(runes[tailStart:])
}

func FormatBriefAccessMessage(status int, method, path, extra string, maxCols int) string {
	prefix := fmt.Sprintf("%d | %s ", status, collapseSingleLine(method))
	cleanPath := collapseSingleLine(path)
	cleanExtra := " " + collapseSingleLine(extra)
	full := prefix + cleanPath + cleanExtra
	if DisplayWidth(full) <= maxCols {
		return full
	}
	if budget := maxCols - DisplayWidth(prefix) - DisplayWidth(cleanExtra); budget >= 12 {
		return prefix + ClipBriefURL(cleanPath, budget) + cleanExtra
	}
	// 时间留首行,IP/完整 trace 移到无重复 logger 前缀的续行。
	duration, metadata, ok := strings.Cut(strings.TrimPrefix(cleanExtra, " | "), " | ")
	if !ok {
		return prefix + ClipBriefURL(cleanPath, maxCols-DisplayWidth(prefix)) + "\n  " + strings.TrimSpace(cleanExtra)
	}
	suffix := " | " + duration
	header := prefix + ClipBriefURL(cleanPath, maxCols-DisplayWidth(prefix+suffix)) + suffix
	if DisplayWidth(metadata)+2 <= BriefTerminalCols {
		return header + "\n  " + metadata
	}
	if at := strings.Index(metadata, "trace="); at >= 0 {
		return header + "\n  " + strings.TrimRight(metadata[:at], " |") + "\n  " + metadata[at:]
	}
	return header + "\n  " + ClipBriefURL(metadata, BriefTerminalCols-2)
}

// FormatBriefBodyMessages 根据 access 已占行数合并正文,日志仍最多三条显示行。
func FormatBriefBodyMessages(request, response string, lines, maxCols int) []string {
	if lines <= 0 {
		return nil
	}
	parts := make([]string, 0, 2)
	if request != "" {
		parts = append(parts, "=> "+request)
	}
	if response != "" {
		parts = append(parts, "<= "+response)
	}
	if len(parts) == 2 && lines == 1 {
		budget := (maxCols - 7) / 2
		req, _ := truncateDisplayWidth(request, budget, "")
		res, _ := truncateDisplayWidth(response, maxCols-7-DisplayWidth(req), "")
		return []string{"=> " + req + " <= " + res}
	}
	for i := range parts {
		parts[i], _ = truncateDisplayWidth(parts[i], maxCols, "")
	}
	return parts
}

// FormatBriefSingleLine 将文本/JSON 格式化为简约单行预览(严格不含换行且显示列宽 <= maxCols),供出站与入站请求日志共用.
func FormatBriefSingleLine(raw string, maxCols int) string {
	if raw == "" {
		return ""
	}
	return formatBriefBytes([]byte(raw), maxCols)
}

func formatBriefBytes(body []byte, maxCols int) string {
	if len(body) == 0 {
		return ""
	}
	origBytes := len(body)
	clean := TrimIncompleteUTF8Tail(body)
	if hasBinaryOrControlBytes(clean) {
		return fmt.Sprintf("<binary body %d bytes>", origBytes)
	}
	text := ""
	if s, ok := compactJSON(clean); ok {
		text = s
	} else {
		text = string(clean)
	}
	line := collapseSingleLine(text)
	if line == "" {
		return ""
	}
	if DisplayWidth(line) <= maxCols {
		return line
	}
	sizeSuffix := fmt.Sprintf(" (%s)", formatByteSize(origBytes))
	clipped, _ := truncateDisplayWidth(line, maxCols, sizeSuffix)
	return clipped
}

func formatBriefResponseBody(res HttpLogResponse) string {
	if len(res.Body) == 0 {
		return ""
	}
	if encoding := strings.TrimSpace(res.Headers.Get("Content-Encoding")); encoding != "" && !strings.EqualFold(encoding, "identity") {
		line, _ := truncateDisplayWidth(fmt.Sprintf("<encoded body %d bytes; content-encoding=%s>", len(res.Body), encoding), BriefBodyMaxCols, "")
		return line
	}
	if ct := res.Headers.Get("Content-Type"); isBinaryContentType(ct) {
		if bytes.HasPrefix(res.Body, []byte("<binary ")) && bytes.HasSuffix(res.Body, []byte(">")) {
			clipped, _ := truncateDisplayWidth(collapseSingleLine(string(res.Body)), BriefBodyMaxCols, "")
			return clipped
		}
		line, _ := truncateDisplayWidth(fmt.Sprintf("<binary %s %d bytes>", ct, len(res.Body)), BriefBodyMaxCols, "")
		return line
	}
	return formatBriefBytes(res.Body, BriefBodyMaxCols)
}

func formatBody(body []byte) string {
	if len(body) == 0 {
		return ""
	}
	if hasBinaryOrControlBytes(body) {
		return fmt.Sprintf("<binary body %d bytes>", len(body))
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

func formatResponseBody(res HttpLogResponse) string {
	if len(res.Body) == 0 {
		return ""
	}
	if encoding := strings.TrimSpace(res.Headers.Get("Content-Encoding")); encoding != "" && !strings.EqualFold(encoding, "identity") {
		return fmt.Sprintf("<encoded body %d bytes; content-encoding=%s>", len(res.Body), encoding)
	}
	if ct := res.Headers.Get("Content-Type"); isBinaryContentType(ct) {
		if bytes.HasPrefix(res.Body, []byte("<binary ")) && bytes.HasSuffix(res.Body, []byte(">")) {
			return string(res.Body)
		}
		return fmt.Sprintf("<binary %s %d bytes>", ct, len(res.Body))
	}
	return formatBody(res.Body)
}

func truncateBody(formatted string) string {
	if isDev {
		return formatted
	}
	if runes := []rune(formatted); len(runes) > 200 {
		return string(runes[:200]) + "..."
	}
	return formatted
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

	resBody := formatResponseBody(res)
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
	appendBorderedBody(&b, pipe, truncateBody(formatResponseBody(res)))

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
	return formatBrief(label, HttpLogRequest{Method: req.Method, URL: req.URL},
		HttpLogResponse{Status: res.Status, DurationMs: res.DurationMs})
}

// formatBrief 简约模式出站 HTTP 格式: 严格 1~3 条 120 列终端显示行(首行计入 logger 前缀预算, 第 2/3 行独立起行)
func formatBrief(label string, req HttpLogRequest, res HttpLogResponse) string {
	var b strings.Builder
	cleanLabel := collapseSingleLine(label)
	plainDuration := ""
	duration := ""
	if res.DurationMs > 0 {
		plainDuration = fmt.Sprintf(" (%dms)", res.DurationMs)
		duration = fmt.Sprintf(" (%s)", ColorDuration(res.DurationMs))
	}
	cleanURL := collapseSingleLine(req.URL)
	fixedPlain := fmt.Sprintf("[%s] %s  -> %d%s", cleanLabel, req.Method, res.Status, plainDuration)
	urlBudget := BriefMessageCols("HTTP") - DisplayWidth(fixedPlain)
	if urlBudget >= 12 {
		cleanURL = ClipBriefURL(cleanURL, urlBudget)
	}
	header := fmt.Sprintf("%s %s %s %s %s%s",
		boldCyan("["+cleanLabel+"]"),
		ColorMethod(req.Method),
		colorURL(cleanURL),
		dim("->"),
		ColorStatus(res.Status),
		duration,
	)
	if DisplayWidth(header) > BriefMessageCols("HTTP") {
		plainHeader := fmt.Sprintf("[%s] %s %s -> %d%s", cleanLabel, req.Method, cleanURL, res.Status, plainDuration)
		header, _ = truncateDisplayWidth(plainHeader, BriefMessageCols("HTTP"), "")
	}
	b.WriteString(header + "\n")
	if reqLine := formatBriefBytes(req.Body, BriefBodyMaxCols); reqLine != "" {
		b.WriteString(fmt.Sprintf("  %s %s\n", dim("=>"), reqLine))
	}
	if resLine := formatBriefResponseBody(res); resLine != "" {
		arrow := dim("<=")
		if res.Status == 0 || res.Status >= 400 {
			arrow = yellow("<=")
		}
		b.WriteString(fmt.Sprintf("  %s %s\n", arrow, resLine))
	}
	return b.String()
}

type LogOptions struct {
	Compact bool
}

func LogHttpExchange(req HttpLogRequest, res HttpLogResponse, label string, opts ...LogOptions) {
	style := getActiveStyle()
	if style == styleOff {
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
	case style == styleCompact:
		formatted = formatBrief(label, req, res)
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
