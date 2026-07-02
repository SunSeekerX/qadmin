package isayhandler

// AddReq 新增 iSay 请求
type AddReq struct {
	Content string `json:"content"`
	Status  string `json:"status"`
}

// UpdateReq 编辑 iSay 请求
type UpdateReq struct {
	ID      int    `json:"id"`
	Content string `json:"content"`
	Status  string `json:"status"`
}
