package observability

// 错误观测纯函数, 逐函数对齐 NestJS server/src/common/observability.ts(指纹/分类两端必须同口径, 否则同一错误分裂成两组)

import (
	"crypto/sha256"
	"encoding/hex"
	"fmt"
	"net/url"
	"regexp"
	"strconv"
	"strings"
)

type observabilityEvent struct {
	EventID         string
	SessionID       string
	ClientRequestID string
	Type            string
	Path            string
	Status          int
}

var (
	traceSuffixRe     = regexp.MustCompile(` ?[(]trace: [A-Za-z0-9._:-]{1,128}[)]$`)
	messageSpaceRe    = regexp.MustCompile(`[ \t\r\n]+`)
	apiPrefixRe       = regexp.MustCompile(`^/api(?:-go|-nest|-rust)?/`)
	digitsRe          = regexp.MustCompile(`^\d+$`)
	hexAddressRe      = regexp.MustCompile(`0x[0-9a-fA-F]+`)
	pathQueryHashRe   = regexp.MustCompile(`[?#]`)
	environmentStatus = map[int]bool{408: true, 502: true, 503: true, 504: true, 521: true, 522: true, 523: true, 524: true, 525: true, 526: true, 529: true}
)

// jsTrimSet 对齐 JS 正则 [\s\u0085]: ECMAScript 空白 + 行终止符 + NEL(按码点构造, 源码保持 ASCII)
var jsTrimSet = string([]rune{9, 10, 11, 12, 13, 32, 0x85, 0xa0, 0x1680, 0x2000, 0x2001, 0x2002, 0x2003, 0x2004, 0x2005,
	0x2006, 0x2007, 0x2008, 0x2009, 0x200a, 0x2028, 0x2029, 0x202f, 0x205f, 0x3000, 0xfeff})

// capText 按 UTF-8 字节截断且不切断多字节字符(对齐 capObservabilityText / apiAccessText)
func capText(value string, limit int) string {
	if len(value) <= limit {
		return value
	}
	end := limit
	for end > 0 && value[end]&0xc0 == 0x80 {
		end--
	}
	return value[:end]
}

func observabilityPath(value string) string {
	raw := capText(value, 1024)
	if raw == "" {
		return ""
	}
	base, _ := url.Parse("http://observability.invalid")
	if ref, err := url.Parse(raw); err == nil {
		return capText(base.ResolveReference(ref).EscapedPath(), 512)
	}
	return capText(pathQueryHashRe.Split(raw, 2)[0], 512)
}

func observabilityCategory(errorType string, status, code int, message string) string {
	if errorType == "layout_warning" || strings.HasPrefix(message, "ResizeObserver loop") {
		return "layout"
	}
	effective := code
	if status >= 400 {
		effective = status
	}
	if environmentStatus[effective] {
		return "environment"
	}
	if effective >= 400 && effective < 500 || effective == 601 {
		return "access"
	}
	if effective == 0 && (errorType == "api_error" || errorType == "network_error" || errorType == "timeout_error") {
		return "environment"
	}
	return "application"
}

func observabilityFingerprint(source, errorType, method, path string, status, code int, message, stack string) string {
	parts := strings.Split(apiPrefixRe.ReplaceAllString(path, "/"), "/")
	for index, part := range parts {
		if digitsRe.MatchString(part) {
			parts[index] = ":id"
		}
	}
	normalizedMessage := strings.Trim(messageSpaceRe.ReplaceAllString(message, " "), jsTrimSet)
	normalizedMessage = traceSuffixRe.ReplaceAllString(normalizedMessage, "")
	stackLines := strings.Split(stack, "\n")
	if len(stackLines) > 5 {
		stackLines = stackLines[:5]
	}
	if strings.HasPrefix(stack, "goroutine ") {
		stackLines[0] = "goroutine"
		for index := 1; index < len(stackLines); index++ {
			stackLines[index] = hexAddressRe.ReplaceAllString(stackLines[index], "0x...")
		}
	}
	sum := sha256.Sum256([]byte(strings.Join([]string{
		source, errorType, strings.ToUpper(method), strings.Join(parts, "/"), strconv.Itoa(status), strconv.Itoa(code), normalizedMessage,
		strings.Join(stackLines, "\n"),
	}, "\n")))
	return hex.EncodeToString(sum[:])[:32]
}

func observabilityEventHash(event observabilityEvent) string {
	var identity []string
	if event.EventID != "" {
		identity = []string{"id", event.EventID}
	} else if event.ClientRequestID != "" {
		identity = []string{"request", event.SessionID, event.ClientRequestID, event.Type, event.Path, fmt.Sprint(event.Status)}
	}
	if len(identity) == 0 {
		return ""
	}
	sum := sha256.Sum256([]byte(strings.Join(identity, "\n")))
	return hex.EncodeToString(sum[:])
}

// 存量行在读侧派生, 与 Nest OBSERVABILITY_*_SQL 逐字一致
const observabilityCategorySQL = "if(category != '', category, multiIf(error_type = 'layout_warning' OR startsWith(message, 'ResizeObserver loop'), 'layout', if(status_code >= 400, status_code, business_code) IN (408,502,503,504,521,522,523,524,525,526,529), 'environment', if(status_code >= 400, status_code, business_code) >= 400 AND if(status_code >= 400, status_code, business_code) < 500 OR if(status_code >= 400, status_code, business_code) = 601, 'access', error_type IN ('api_error','network_error','timeout_error') AND if(status_code >= 400, status_code, business_code) = 0, 'environment', 'application'))"

const trimCharsSQL = "concat(char(9,10,11,12,13,32),unhex('c285c2a0e19a80e28080e28081e28082e28083e28084e28085e28086e28087e28088e28089e2808ae280a8e280a9e280afe2819fe38080efbbbf'))"
const messageSQL = "replaceRegexpAll(replaceRegexpAll(message,concat('[ ',char(9),char(10),char(13),']+'),' '),concat('^['," + trimCharsSQL + ",']+|['," + trimCharsSQL + ",']+$'),'')"
const traceSuffixSQL = "concat(' ?[(]trace: [A-Za-z0-9._:-]',char(123),'1,128',char(125),'[)]$')"
const normalizedMessageSQL = "replaceRegexpOne(" + messageSQL + "," + traceSuffixSQL + ",'')"
const normalizedPathSQL = "arrayStringConcat(arrayMap(part -> if(match(part,'^[0-9]+$'),':id',part),splitByChar('/',replaceRegexpOne(path,'^/api(-go|-nest|-rust)?/','/'))),'/')"
const stackLinesSQL = "arraySlice(splitByChar(char(10),stack),1,5)"
const normalizedStackSQL = "arrayStringConcat(arrayMap((line,index) -> if(startsWith(stack,'goroutine '),if(index=1,'goroutine',replaceRegexpAll(line,'0x[0-9a-fA-F]+','0x...')),line)," + stackLinesSQL + ",arrayEnumerate(" + stackLinesSQL + ")),char(10))"
const canonicalFingerprintSQL = "substring(lower(hex(SHA256(concat(source,char(10),error_type,char(10),upper(method),char(10)," + normalizedPathSQL + ",char(10),toString(status_code),char(10),toString(business_code),char(10)," + normalizedMessageSQL + ",char(10)," + normalizedStackSQL + ")))),1,32)"
const observabilityFingerprintSQL = "if(event_id != '' AND NOT match(" + messageSQL + "," + traceSuffixSQL + "),fingerprint," + canonicalFingerprintSQL + ")"
