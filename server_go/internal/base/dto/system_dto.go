package dto

import (
	"encoding/json"

	basemodel "server_go/internal/base/model"
)

// ========== User ==========

// UserListReq 用户列表查询
type UserListReq struct {
	UserName    string `form:"userName"`
	Phonenumber string `form:"phonenumber"`
	Status      string `form:"status"`
	DeptID      *int   `form:"deptId"`
	BeginTime   string `form:"params[beginTime]"`
	EndTime     string `form:"params[endTime]"`
	PageNum     int    `form:"pageNum,default=1"`
	PageSize    int    `form:"pageSize,default=10"`
	// TenantID 租户隔离过滤，由 handler 从请求上下文注入（form:"-" 禁客户端伪造）；nil=不过滤
	TenantID *int `form:"-"`
}

// CreateUserReq 新增用户请求（含岗位和角色关联）
type CreateUserReq struct {
	User    basemodel.SysUser `json:"-"`
	PostIds []int             `json:"postIds"`
	RoleIds []int             `json:"roleIds"`
}

// UnmarshalJSON 自定义反序列化：SysUser 的 Password 有 json:"-"，需要手动解析
func (r *CreateUserReq) UnmarshalJSON(data []byte) error {
	var raw map[string]json.RawMessage
	if err := json.Unmarshal(data, &raw); err != nil {
		return err
	}
	if err := json.Unmarshal(data, &r.User); err != nil {
		return err
	}
	if pwd, ok := raw["password"]; ok {
		var password string
		json.Unmarshal(pwd, &password)
		r.User.Password = password
	}
	if v, ok := raw["postIds"]; ok {
		if err := json.Unmarshal(v, &r.PostIds); err != nil {
			return err
		}
	}
	if v, ok := raw["roleIds"]; ok {
		if err := json.Unmarshal(v, &r.RoleIds); err != nil {
			return err
		}
	}
	return nil
}

// UpdateUserReq 编辑用户请求（含岗位和角色关联）
type UpdateUserReq struct {
	User                 basemodel.SysUser `json:"-"`
	PostIds              []int             `json:"postIds"`
	RoleIds              []int             `json:"roleIds"`
	HasAllowMultiSession bool              `json:"-"` // JSON 中是否显式提供了 allowMultiSession
}

func (r *UpdateUserReq) UnmarshalJSON(data []byte) error {
	var raw map[string]json.RawMessage
	if err := json.Unmarshal(data, &raw); err != nil {
		return err
	}
	json.Unmarshal(data, &r.User)
	if v, ok := raw["postIds"]; ok {
		json.Unmarshal(v, &r.PostIds)
	}
	if v, ok := raw["roleIds"]; ok {
		json.Unmarshal(v, &r.RoleIds)
	}
	_, r.HasAllowMultiSession = raw["allowMultiSession"]
	return nil
}

// ResetPwdReq 重置密码
type ResetPwdReq struct {
	UserID   int    `json:"userId"`
	Password string `json:"password"`
}

// ChangeUserStatusReq 修改用户状态
type ChangeUserStatusReq struct {
	UserID int    `json:"userId"`
	Status string `json:"status"`
}

// UpdateProfilePwdReq 修改自身密码
type UpdateProfilePwdReq struct {
	OldPassword string `json:"oldPassword"`
	NewPassword string `json:"newPassword"`
}

// UpdatePaginationPrefReq 保存个人某位置选择的 pageSize
type UpdatePaginationPrefReq struct {
	Key  string `json:"key" binding:"required,max=100"`
	Size int    `json:"size" binding:"required,min=1,max=1000"`
}

// ImportedUserRow 导入用户行
type ImportedUserRow struct {
	UserName    string
	NickName    string
	Phonenumber string
	Password    string
	Status      string
	DeptID      *int // 可选，导入行带 deptId 时校验归属本租户后挂载（对齐 NestJS resolveDept）
}

// ========== Role ==========

// RoleListReq 角色列表查询
type RoleListReq struct {
	RoleName  string `form:"roleName"`
	RoleKey   string `form:"roleKey"`
	Status    string `form:"status"`
	BeginTime string `form:"params[beginTime]"`
	EndTime   string `form:"params[endTime]"`
	PageNum   int    `form:"pageNum,default=1"`
	PageSize  int    `form:"pageSize,default=10"`
	// TenantID 租户隔离过滤，由 handler 从请求上下文注入（form:"-" 禁客户端伪造）；nil=不过滤
	TenantID *int `form:"-"`
}

// CreateRoleReq 新增角色
type CreateRoleReq struct {
	RoleName          string `json:"roleName"`
	RoleKey           string `json:"roleKey"`
	RoleSort          int    `json:"roleSort"`
	Status            string `json:"status"`
	MenuCheckStrictly *bool  `json:"menuCheckStrictly"`
	DeptCheckStrictly *bool  `json:"deptCheckStrictly"`
	MenuIds           []int  `json:"menuIds"`
	Remark            string `json:"remark"`
}

// UpdateRoleReq 编辑角色
type UpdateRoleReq struct {
	RoleID            int    `json:"roleId"`
	RoleName          string `json:"roleName"`
	RoleKey           string `json:"roleKey"`
	RoleSort          int    `json:"roleSort"`
	Status            string `json:"status"`
	MenuCheckStrictly *bool  `json:"menuCheckStrictly"`
	DeptCheckStrictly *bool  `json:"deptCheckStrictly"`
	MenuIds           []int  `json:"menuIds"`
	Remark            string `json:"remark"`
}

// DataScopeReq 修改角色数据权限
type DataScopeReq struct {
	RoleID            int    `json:"roleId"`
	DataScope         string `json:"dataScope"`
	DeptIDs           []int  `json:"deptIds"`
	DeptCheckStrictly *bool  `json:"deptCheckStrictly"`
}

// ChangeRoleStatusReq 修改角色状态
type ChangeRoleStatusReq struct {
	RoleID int    `json:"roleId"`
	Status string `json:"status"`
}

// CancelAuthUserReq 取消用户角色授权
type CancelAuthUserReq struct {
	UserID int `json:"userId"`
	RoleID int `json:"roleId"`
}

// ========== Dept ==========

// CreateDeptReq 新增部门
type CreateDeptReq struct {
	ParentId int    `json:"parentId"`
	DeptName string `json:"deptName"`
	OrderNum int    `json:"orderNum"`
	Leader   string `json:"leader"`
	Phone    string `json:"phone"`
	Email    string `json:"email"`
	Status   string `json:"status"`
}

// UpdateDeptReq 编辑部门
type UpdateDeptReq struct {
	DeptId   int    `json:"deptId"`
	ParentId int    `json:"parentId"`
	DeptName string `json:"deptName"`
	OrderNum int    `json:"orderNum"`
	Leader   string `json:"leader"`
	Phone    string `json:"phone"`
	Email    string `json:"email"`
	Status   string `json:"status"`
}

// ========== Config ==========

// ConfigListOpts 系统配置列表查询
type ConfigListOpts struct {
	ConfigName string
	ConfigKey  string
	ConfigType string
	BeginTime  string
	EndTime    string
	PageNum    int
	PageSize   int
}

// ========== DictType ==========

// DictTypeListReq 字典类型列表查询
type DictTypeListReq struct {
	DictName  string `form:"dictName"`
	DictType  string `form:"dictType"`
	Status    string `form:"status"`
	BeginTime string `form:"params[beginTime]"`
	EndTime   string `form:"params[endTime]"`
	PageNum   int    `form:"pageNum,default=1"`
	PageSize  int    `form:"pageSize,default=10"`
}

// ========== DictData ==========

// DictDataListReq 字典数据列表查询
type DictDataListReq struct {
	DictType  string `form:"dictType"`
	DictLabel string `form:"dictLabel"`
	Status    string `form:"status"`
	PageNum   int    `form:"pageNum,default=1"`
	PageSize  int    `form:"pageSize,default=10"`
}

// ========== Post ==========

// PostListReq 岗位列表查询
type PostListReq struct {
	PostCode string `form:"postCode"`
	PostName string `form:"postName"`
	Status   string `form:"status"`
	PageNum  int    `form:"pageNum,default=1"`
	PageSize int    `form:"pageSize,default=10"`
}

// ========== Notice ==========

// NoticeListReq 通知公告列表查询
type NoticeListReq struct {
	NoticeTitle string `form:"noticeTitle"`
	NoticeType  string `form:"noticeType"`
	CreateBy    string `form:"createBy"`
	PageNum     int    `form:"pageNum,default=1"`
	PageSize    int    `form:"pageSize,default=10"`
}

// ========== Menu ==========

// MenuListReq 菜单列表查询
type MenuListReq struct {
	MenuName string `form:"menuName"`
	Status   string `form:"status"`
}

// ========== Online ==========

// ResOnlineUser 在线用户响应投影：仅含可公开字段，剔除 jwtToken/sessionId
// 写入侧 Redis 记录结构为 OnlineInfo（含 token，内部用，保持不动）
// 对标 Rust mon_online_dto.rs::OnlineUser、NestJS res-online.dto.ts（均省略 jwtToken）
type ResOnlineUser struct {
	TokenID       string `json:"tokenId"`
	UserName      string `json:"userName"`
	Browser       string `json:"browser"`
	DeptName      string `json:"deptName"`
	IPAddr        string `json:"ipaddr"`
	LoginTime     string `json:"loginTime"`
	OS            string `json:"os"`
	LoginLocation string `json:"loginLocation"`
	ExpireSec     int64  `json:"expireSec"`  // 会话剩余秒数，-1=无过期时间
	ExpireTime    string `json:"expireTime"` // 会话过期时刻（UTC 裸串，expireSec<0 时为空串）
}

// OnlineListResult 在线用户列表结果
type OnlineListResult struct {
	Rows  []ResOnlineUser `json:"rows"`
	Total int             `json:"total"`
}

