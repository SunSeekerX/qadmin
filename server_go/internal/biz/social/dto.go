package social

// SocialLoginReq 社交登录请求
type SocialLoginReq struct {
	Type        string `json:"type"`
	Code        string `json:"code"`
	RedirectURI string `json:"redirectUri"`
}

// SocialBindReq 社交账号绑定请求
type SocialBindReq struct {
	Type        string `json:"type"`
	Code        string `json:"code"`
	RedirectURI string `json:"redirectUri"`
}
