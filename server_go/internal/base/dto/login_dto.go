package dto

import "encoding/json"

// LoginReq 登录请求
// 自定义 UnmarshalJSON 检测 password: null（Go 默认把 null 反序列化为 ""，需主动拒绝）
type LoginReq struct {
	UserName string `json:"userName"`
	Username string `json:"username"`
	Password string `json:"password"`
	Code     string `json:"code"`
	UUID     string `json:"uuid"`

	PasswordNull bool `json:"-"` // password JSON 值为 null 时置 true
}

func (r *LoginReq) UnmarshalJSON(data []byte) error {
	// 先解到 raw map 检测 null 字面量
	var raw map[string]json.RawMessage
	if err := json.Unmarshal(data, &raw); err != nil {
		return err
	}
	if pwd, ok := raw["password"]; ok && string(pwd) == "null" {
		r.PasswordNull = true
	}
	// 解到匿名结构（避免递归）
	type plain LoginReq
	var p plain
	if err := json.Unmarshal(data, &p); err != nil {
		return err
	}
	r.UserName = p.UserName
	r.Username = p.Username
	r.Password = p.Password
	r.Code = p.Code
	r.UUID = p.UUID
	return nil
}

// RegisterReq 注册请求
type RegisterReq struct {
	UserName    string `json:"userName"`
	Username    string `json:"username"`
	Password    string `json:"password" binding:"required"`
	NickName    string `json:"nickName"`
	Email       string `json:"email"`
	Phonenumber string `json:"phonenumber"`
}

// LoginResult 登录结果
type LoginResult struct {
	Token string `json:"token"`
}

// RoleObj 完整角色对象，写入 AdminRoles 供 DataScope 使用
type RoleObj struct {
	RoleID    int    `json:"roleId"`
	RoleKey   string `json:"roleKey"`
	DataScope string `json:"dataScope"`
	TenantID  int    `gorm:"column:tenant_id" json:"-"`
}

// OnlineInfo 在线信息，写入 AdminOnline
// JSON 字段名必须与 OnlineService.ResOnlineUser 一致（jwtToken/sessionId 仅内部用，不回吐）
type OnlineInfo struct {
	TokenID       string `json:"tokenId"`
	UserName      string `json:"userName"`
	Browser       string `json:"browser"`
	OS            string `json:"os"`
	IPAddr        string `json:"ipaddr"`
	LoginLocation string `json:"loginLocation"`
	LoginTime     string `json:"loginTime"`
	DeptName      string `json:"deptName"`
	SessionID     string `json:"sessionId,omitempty"`
	JWTToken      string `json:"jwtToken,omitempty"`
}
