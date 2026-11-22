package notify

// SendTestReq 发送测试站内信请求
type SendTestReq struct {
	TemplateCode string         `json:"templateCode"`
	UserID       int            `json:"userId"`
	Params       map[string]any `json:"params"`
}

// ReadReq 标记已读请求
type ReadReq struct {
	IDs []int `json:"ids"`
}
