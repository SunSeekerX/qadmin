package mail

// SendTestReq 发送测试邮件请求
type SendTestReq struct {
	To           string         `json:"to"`
	TemplateCode string         `json:"templateCode"`
	Params       map[string]any `json:"params"`
}
