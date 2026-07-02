package sensitiveword

// WordBody 敏感词新增/编辑请求
type WordBody struct {
	ID     int    `json:"id"`
	Word   string `json:"word"`
	Status string `json:"status"`
}

// TestReq 敏感词检测请求
type TestReq struct {
	Text string `json:"text"`
}
