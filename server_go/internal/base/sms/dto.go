package sms

// SendTestReq 发送测试短信请求（字段单独解析，见 handler.SendTest）
type SendTestReq struct {
	Mobile       string `json:"mobile"`
	TemplateCode string `json:"templateCode"`
}
