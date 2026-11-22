package sms

import (
	"bytes"
	"crypto/hmac"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"sort"
	"strings"
	"time"

	"github.com/google/uuid"

	"server_go/internal/base/sms/model"
	"server_go/pkg/logger"
)

// 短信发送器，等价芋道 SmsClient / 对齐 NestJS sms_sender.ts
// 内置渠道：debug（仅打印）/ http（通用网关）/ aliyun（Dysmsapi V3）/ tencent（v3 签名）

// SendResult 发送结果
type SendResult struct {
	Success bool   `json:"success"`
	Error   string `json:"error,omitempty"`
}

// Sender 发送器接口
type Sender interface {
	Send(channel *model.SmsChannel, mobile, content, apiTemplateID string, params map[string]any) SendResult
}

var smsHTTPClient = &http.Client{Timeout: 10 * time.Second}
var smsLog = logger.Named("SmsSender")

func sha256Hex(data string) string {
	sum := sha256.Sum256([]byte(data))
	return hex.EncodeToString(sum[:])
}

func hmac256(key []byte, data string) []byte {
	m := hmac.New(sha256.New, key)
	m.Write([]byte(data))
	return m.Sum(nil)
}

// percentCode 阿里云 RPC 风格 percent 编码（空格→%20，*→%2A，~ 保留）
func percentCode(s string) string {
	e := url.QueryEscape(s)
	e = strings.ReplaceAll(e, "+", "%20")
	e = strings.ReplaceAll(e, "*", "%2A")
	e = strings.ReplaceAll(e, "%7E", "~")
	return e
}

// ========== debug ==========

type debugSender struct{}

func (debugSender) Send(_ *model.SmsChannel, mobile, content, _ string, _ map[string]any) SendResult {
	smsLog.Debugf("[SMS-DEBUG] -> %s: %s", mobile, content)
	return SendResult{Success: true}
}

// ========== http 通用网关 ==========

type httpSender struct{}

func (httpSender) Send(channel *model.SmsChannel, mobile, content, apiTemplateID string, params map[string]any) SendResult {
	if channel.APIURL == "" {
		return SendResult{Error: "http 渠道未配置网关地址"}
	}
	params = stripOrderMeta(params)
	payload, _ := json.Marshal(map[string]any{
		"mobile": mobile, "content": content, "signature": channel.Signature,
		"apiKey": channel.APIKey, "apiTemplateId": apiTemplateID, "params": params,
	})
	req, _ := http.NewRequest(http.MethodPost, channel.APIURL, bytes.NewReader(payload))
	req.Header.Set("Content-Type", "application/json")
	res, err := smsHTTPClient.Do(req)
	if err != nil {
		return SendResult{Error: err.Error()}
	}
	defer res.Body.Close()
	io.Copy(io.Discard, io.LimitReader(res.Body, 1<<20))
	if res.StatusCode < 200 || res.StatusCode >= 300 {
		return SendResult{Error: fmt.Sprintf("网关返回 %d", res.StatusCode)}
	}
	return SendResult{Success: true}
}

// ========== 阿里云 Dysmsapi V3（ACS3-HMAC-SHA256）==========

type aliyunSender struct{}

const aliyunHost = "dysmsapi.aliyuncs.com"
const aliyunVersion = "2017-05-25"

func (aliyunSender) Send(channel *model.SmsChannel, mobile, _content, apiTemplateID string, params map[string]any) SendResult {
	if channel.APIKey == "" || channel.APISecret == "" {
		return SendResult{Error: "aliyun 渠道未配置 apiKey/apiSecret"}
	}
	if channel.Signature == "" {
		return SendResult{Error: "aliyun 渠道未配置短信签名"}
	}
	paramJSON, _ := json.Marshal(orEmpty(stripOrderMeta(params)))
	query := map[string]string{
		"PhoneNumbers":  mobile,
		"SignName":      channel.Signature,
		"TemplateCode":  apiTemplateID,
		"TemplateParam": string(paramJSON),
	}
	keys := sortedKeys(query)
	parts := make([]string, 0, len(keys))
	for _, k := range keys {
		parts = append(parts, percentCode(k)+"="+percentCode(query[k]))
	}
	canonicalQuery := strings.Join(parts, "&")
	hashedPayload := sha256Hex("")
	date := time.Now().UTC().Format("2006-01-02T15:04:05Z")
	headers := map[string]string{
		"host":                  aliyunHost,
		"x-acs-version":         aliyunVersion,
		"x-acs-action":          "SendSms",
		"x-acs-date":            date,
		"x-acs-signature-nonce": uuid.NewString(),
		"x-acs-content-sha256":  hashedPayload,
	}
	signKeys := sortedKeys(headers)
	var canonicalHeaders strings.Builder
	for _, k := range signKeys {
		canonicalHeaders.WriteString(k + ":" + strings.TrimSpace(headers[k]) + "\n")
	}
	signedHeaders := strings.Join(signKeys, ";")
	canonicalRequest := strings.Join([]string{"POST", "/", canonicalQuery, canonicalHeaders.String(), signedHeaders, hashedPayload}, "\n")
	stringToSign := "ACS3-HMAC-SHA256\n" + sha256Hex(canonicalRequest)
	signature := hex.EncodeToString(hmac256([]byte(channel.APISecret), stringToSign))
	headers["Authorization"] = fmt.Sprintf("ACS3-HMAC-SHA256 Credential=%s, SignedHeaders=%s, Signature=%s", channel.APIKey, signedHeaders, signature)

	req, _ := http.NewRequest(http.MethodPost, "https://"+aliyunHost+"/?"+canonicalQuery, strings.NewReader(""))
	for k, v := range headers {
		req.Header.Set(k, v)
	}
	res, err := smsHTTPClient.Do(req)
	if err != nil {
		return SendResult{Error: err.Error()}
	}
	defer res.Body.Close()
	body, _ := io.ReadAll(io.LimitReader(res.Body, 1<<20))
	var data struct {
		Code, Message string
	}
	_ = json.Unmarshal(body, &data)
	if data.Code == "OK" {
		return SendResult{Success: true}
	}
	return SendResult{Error: fmt.Sprintf("%s: %s", firstNonEmpty(data.Code, fmt.Sprint(res.StatusCode)), firstNonEmpty(data.Message, "阿里云短信发送失败"))}
}

// ========== 腾讯云 v3（TC3-HMAC-SHA256）==========

type tencentSender struct{}

const tencentHost = "sms.tencentcloudapi.com"
const tencentVersion = "2021-01-11"
const tencentRegion = "ap-guangzhou"

func (tencentSender) Send(channel *model.SmsChannel, mobile, _content, apiTemplateID string, params map[string]any) SendResult {
	fields := strings.Fields(strings.TrimSpace(channel.APIKey))
	if len(fields) < 2 {
		return SendResult{Error: `tencent 渠道 apiKey 需配置为 "secretId sdkAppId"`}
	}
	secretID, sdkAppID := fields[0], fields[1]
	if channel.APISecret == "" {
		return SendResult{Error: "tencent 渠道未配置 apiSecret"}
	}
	action := "SendSms"
	body := map[string]any{
		"PhoneNumberSet":   []string{mobile},
		"SmsSdkAppId":      sdkAppID,
		"SignName":         channel.Signature,
		"TemplateId":       apiTemplateID,
		"TemplateParamSet": orderedValues(params),
	}
	bodyJSON, _ := json.Marshal(body)
	timestamp := time.Now().Unix()
	date := time.Unix(timestamp, 0).UTC().Format("2006-01-02")
	canonicalHeaders := fmt.Sprintf("content-type:application/json; charset=utf-8\nhost:%s\nx-tc-action:%s\n", tencentHost, strings.ToLower(action))
	signedHeaders := "content-type;host;x-tc-action"
	canonicalRequest := strings.Join([]string{"POST", "/", "", canonicalHeaders, signedHeaders, sha256Hex(string(bodyJSON))}, "\n")
	credentialScope := date + "/sms/tc3_request"
	stringToSign := fmt.Sprintf("TC3-HMAC-SHA256\n%d\n%s\n%s", timestamp, credentialScope, sha256Hex(canonicalRequest))
	secretDate := hmac256([]byte("TC3"+channel.APISecret), date)
	secretService := hmac256(secretDate, "sms")
	secretSigning := hmac256(secretService, "tc3_request")
	signature := hex.EncodeToString(hmac256(secretSigning, stringToSign))

	req, _ := http.NewRequest(http.MethodPost, "https://"+tencentHost, bytes.NewReader(bodyJSON))
	req.Header.Set("Content-Type", "application/json; charset=utf-8")
	req.Header.Set("Host", tencentHost)
	req.Header.Set("X-TC-Action", action)
	req.Header.Set("X-TC-Timestamp", fmt.Sprint(timestamp))
	req.Header.Set("X-TC-Version", tencentVersion)
	req.Header.Set("X-TC-Region", tencentRegion)
	req.Header.Set("Authorization", fmt.Sprintf("TC3-HMAC-SHA256 Credential=%s/%s, SignedHeaders=%s, Signature=%s", secretID, credentialScope, signedHeaders, signature))
	res, err := smsHTTPClient.Do(req)
	if err != nil {
		return SendResult{Error: err.Error()}
	}
	defer res.Body.Close()
	raw, _ := io.ReadAll(io.LimitReader(res.Body, 1<<20))
	var data struct {
		Response struct {
			Error         *struct{ Code, Message string }
			SendStatusSet []struct{ Code, Message string }
		}
	}
	_ = json.Unmarshal(raw, &data)
	if data.Response.Error != nil {
		return SendResult{Error: fmt.Sprintf("%s: %s", data.Response.Error.Code, data.Response.Error.Message)}
	}
	if len(data.Response.SendStatusSet) > 0 {
		st := data.Response.SendStatusSet[0]
		if st.Code == "Ok" {
			return SendResult{Success: true}
		}
		return SendResult{Error: fmt.Sprintf("%s: %s", st.Code, st.Message)}
	}
	return SendResult{Error: "腾讯云短信发送失败"}
}

type unsupportedSender struct{ code string }

func (u unsupportedSender) Send(*model.SmsChannel, string, string, string, map[string]any) SendResult {
	return SendResult{Error: fmt.Sprintf("短信渠道[%s]暂未实现，请使用 debug/http/aliyun/tencent 或扩展 sender", u.code)}
}

// CreateSender 按渠道编码构造发送器，对齐 NestJS createSmsSender
func CreateSender(code string) Sender {
	switch code {
	case "http":
		return httpSender{}
	case "debug":
		return debugSender{}
	case "aliyun":
		return aliyunSender{}
	case "tencent":
		return tencentSender{}
	default:
		return unsupportedSender{code: code}
	}
}

func sortedKeys(m map[string]string) []string {
	keys := make([]string, 0, len(m))
	for k := range m {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	return keys
}

func orEmpty(m map[string]any) map[string]any {
	if m == nil {
		return map[string]any{}
	}
	return m
}

// orderedValues 取 params 值并保持调用方传入顺序。
// Go 的 map 迭代顺序不稳定，所以这里只在明确顺序容器时保序；普通 map 回退字典序，
// 避免不同运行时随机漂移，但调用方应尽量传有序结构。
func orderedValues(m map[string]any) []string {
	keys := extractOrderedKeys(m)
	out := make([]string, 0, len(keys))
	for _, k := range keys {
		if k == "__orderedKeys" {
			continue
		}
		out = append(out, fmt.Sprintf("%v", m[k]))
	}
	return out
}

func firstNonEmpty(a, b string) string {
	if a != "" {
		return a
	}
	return b
}
