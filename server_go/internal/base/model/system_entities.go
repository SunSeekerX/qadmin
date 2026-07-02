package basemodel

import (
	"time"

	"server_go/pkg/types"
)

// SysUser 对应 sys_user
type SysUser struct {
	UserID            int        `gorm:"column:user_id;primaryKey;autoIncrement" json:"userId"`
	DeptID            *int       `gorm:"column:dept_dept_id" json:"deptId"`
	UserName          string     `gorm:"column:user_name;size:30" json:"userName"`
	NickName          string     `gorm:"column:nick_name;size:30" json:"nickName"`
	UserType          string     `gorm:"column:user_type;size:2;default:00" json:"userType"`
	Email             string     `gorm:"column:email;size:50" json:"email"`
	Phonenumber       string     `gorm:"column:phonenumber;size:11" json:"phonenumber"`
	Sex               string     `gorm:"column:sex;size:1;default:0" json:"sex"`
	Avatar            string     `gorm:"column:avatar;size:100" json:"avatar"`
	Password          string     `gorm:"column:password;size:100" json:"-"`
	Salt              string     `gorm:"column:salt;size:20" json:"-"`
	Status            string     `gorm:"column:status;size:1;default:0" json:"status"`
	DelFlag           string     `gorm:"column:del_flag;size:1;default:0" json:"delFlag"`
	LoginIP           string     `gorm:"column:login_ip;size:128" json:"loginIp"`
	LoginDate         *time.Time `gorm:"column:login_date" json:"loginDate"`
	AllowMultiSession int        `gorm:"column:allow_multi_session;default:0" json:"allowMultiSession"`
	DeptDeptName      string     `gorm:"column:dept_dept_name;->" json:"-"`
	Dept              *UserDept  `gorm:"-" json:"dept"`
	Posts             *[]SysPost `gorm:"-" json:"posts,omitempty"`
	Roles             *[]SysRole `gorm:"-" json:"roles,omitempty"`
	TenantID          int        `gorm:"column:tenant_id;default:0" json:"-"` // 多租户隔离列
	types.BaseEntity
}

func (SysUser) TableName() string { return "sys_user" }

// UserDept 用户列表中嵌套的部门信息
type UserDept struct {
	DeptName string `json:"deptName"`
}

// SysRole 对应 sys_role
type SysRole struct {
	RoleID            int    `gorm:"column:role_id;primaryKey;autoIncrement" json:"roleId"`
	RoleName          string `gorm:"column:role_name;size:30" json:"roleName"`
	RoleKey           string `gorm:"column:role_key;size:100" json:"roleKey"`
	RoleSort          int    `gorm:"column:role_sort" json:"roleSort"`
	DataScope         string `gorm:"column:data_scope;size:1;default:1" json:"dataScope"`
	MenuCheckStrictly bool   `gorm:"column:menu_check_strictly;default:1" json:"menuCheckStrictly"`
	DeptCheckStrictly bool   `gorm:"column:dept_check_strictly;default:1" json:"deptCheckStrictly"`
	Status            string `gorm:"column:status;size:1;default:0" json:"status"`
	DelFlag           string `gorm:"column:del_flag;size:1;default:0" json:"delFlag"`
	TenantID          int    `gorm:"column:tenant_id;default:0" json:"-"` // 多租户隔离列
	types.SysBaseEntity
}

func (SysRole) TableName() string { return "sys_role" }

// SysMenu 对应 sys_menu
type SysMenu struct {
	MenuID    int              `gorm:"column:menu_id;primaryKey;autoIncrement" json:"menuId"`
	MenuName  string           `gorm:"column:menu_name;size:50" json:"menuName"`
	ParentID  types.FlexInt    `gorm:"column:parent_menu_id;default:0" json:"parentId"`
	OrderNum  int              `gorm:"column:order_num;default:0" json:"orderNum"`
	Path      string           `gorm:"column:path;size:200;default:''" json:"path"`
	Component *string          `gorm:"column:component;size:255" json:"component"`
	Query     *string          `gorm:"column:query;size:255" json:"query"`
	IsFrame   types.FlexString `gorm:"column:is_frame;size:1;default:1" json:"isFrame"`
	IsCache   types.FlexString `gorm:"column:is_cache;size:1;default:0" json:"isCache"`
	MenuType  string           `gorm:"column:menu_type;size:1" json:"menuType"`
	Visible   string           `gorm:"column:visible;size:1;default:0" json:"visible"`
	Status    string           `gorm:"column:status;size:1;default:0" json:"status"`
	Perms     *string          `gorm:"column:perms;size:100" json:"perms"`
	Icon      string           `gorm:"column:icon;size:100;default:#" json:"icon"`
	Mpath     string           `gorm:"column:mpath;size:255" json:"mpath"`
	types.SysBaseEntity
}

func (SysMenu) TableName() string { return "sys_menu" }

// SysDept 对应 sys_dept
type SysDept struct {
	DeptID       int    `gorm:"column:dept_id;primaryKey;autoIncrement" json:"deptId"`
	ParentDeptID *int   `gorm:"column:parent_dept_id" json:"parentDeptId,omitempty"`
	ParentID     int    `gorm:"-" json:"parentId"` // 前端契约字段，不映射 DB
	Mpath        string `gorm:"column:mpath;size:255;default:''" json:"mpath,omitempty"`
	DeptName     string `gorm:"column:dept_name;size:30" json:"deptName"`
	OrderNum     int    `gorm:"column:order_num;default:0" json:"orderNum"`
	Leader       string `gorm:"column:leader;size:20" json:"leader"`
	Phone        string `gorm:"column:phone;size:11" json:"phone"`
	Email        string `gorm:"column:email;size:50" json:"email"`
	Status       string `gorm:"column:status;size:1;default:0" json:"status"`
	DelFlag      string `gorm:"column:del_flag;size:1;default:0" json:"delFlag"`
	TenantID     int    `gorm:"column:tenant_id;default:0" json:"-"` // 多租户隔离列
	types.SysBaseEntity
}

// FillParentID 从 DB 列填充前端契约字段
func (d *SysDept) FillParentID() {
	if d.ParentDeptID != nil {
		d.ParentID = *d.ParentDeptID
	}
}

func (SysDept) TableName() string { return "sys_dept" }

// SysDictType 对应 sys_dict_type
type SysDictType struct {
	DictID   int    `gorm:"column:dict_id;primaryKey;autoIncrement" json:"dictId"`
	DictName string `gorm:"column:dict_name;size:100" json:"dictName"`
	DictType string `gorm:"column:dict_type;size:100;uniqueIndex" json:"dictType"`
	Status   string `gorm:"column:status;size:1;default:0" json:"status"`
	types.SysBaseEntity
}

func (SysDictType) TableName() string { return "sys_dict_type" }

// SysDictData 对应 sys_dict_data
type SysDictData struct {
	DictCode   int     `gorm:"column:dict_data;primaryKey;autoIncrement" json:"dictCode"`
	DictSort   int     `gorm:"column:dict_sort;default:0" json:"dictSort"`
	DictLabel  string  `gorm:"column:dict_label;size:100" json:"dictLabel"`
	DictValue  string  `gorm:"column:dict_value;size:100" json:"dictValue"`
	DictTypeID *int    `gorm:"column:dict_type_dict_id" json:"dictTypeId,omitempty"`
	DictType   string  `gorm:"-" json:"dictType"` // 前端契约字段，JOIN 填充或前端传入，不映射 DB 列
	CSSClass   *string `gorm:"column:css_class;size:100" json:"cssClass"`
	ListClass  string  `gorm:"column:list_class;size:100" json:"listClass"`
	IsDefault  string  `gorm:"column:is_default;size:1;default:N" json:"isDefault"`
	Status     string  `gorm:"column:status;size:1;default:0" json:"status"`
	types.SysBaseEntity
}

func (SysDictData) TableName() string { return "sys_dict_data" }

// SysConfig 对应 sys_config
type SysConfig struct {
	ConfigID    int    `gorm:"column:config_id;primaryKey;autoIncrement" json:"configId"`
	ConfigName  string `gorm:"column:config_name;size:100" json:"configName"`
	ConfigKey   string `gorm:"column:config_key;size:100;uniqueIndex" json:"configKey"`
	ConfigValue string `gorm:"column:config_value;size:500" json:"configValue"`
	ConfigType  string `gorm:"column:config_type;size:1;default:N" json:"configType"`
	types.SysBaseEntity
}

func (SysConfig) TableName() string { return "sys_config" }

// SysUiPref 后台用户界面偏好（分页挡位记忆等），对应 sys_ui_pref
// [人工决策-2026-06-11 16:00:39] 分页 pageSize 按位置 key 记忆：登录用户存 DB，匿名用户存前端 localStorage
// [人工决策-2026-06-11 17:31:00] 偏好按域分表：本表仅服务后台 SysUser；其他业务用户偏好在各自业务域表
type SysUiPref struct {
	ID         int     `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	UserID     int     `gorm:"column:user_id" json:"userId"`
	Pagination *string `gorm:"column:pagination" json:"pagination"`
	types.SysBaseEntity
}

func (SysUiPref) TableName() string { return "sys_ui_pref" }

// SysPost 对应 sys_post（继承 TenantBaseEntity，按租户隔离，对齐 NestJS SysPost）
type SysPost struct {
	PostID   int    `gorm:"column:post_id;primaryKey;autoIncrement" json:"postId"`
	PostCode string `gorm:"column:post_code;size:64" json:"postCode"`
	PostName string `gorm:"column:post_name;size:50" json:"postName"`
	PostSort int    `gorm:"column:post_sort" json:"postSort"`
	Status   string `gorm:"column:status;size:1;default:0" json:"status"`
	TenantID int    `gorm:"column:tenant_id;default:0" json:"-"` // 多租户隔离列
	types.SysBaseEntity
}

func (SysPost) TableName() string { return "sys_post" }

// SysNotice 对应 sys_notice（继承 TenantBaseEntity，按租户隔离，对齐 NestJS SysNotice）
type SysNotice struct {
	NoticeID      int    `gorm:"column:notice_id;primaryKey;autoIncrement" json:"noticeId"`
	NoticeTitle   string `gorm:"column:notice_title;size:50" json:"noticeTitle"`
	NoticeType    string `gorm:"column:notice_type;size:1" json:"noticeType"`
	NoticeContent string `gorm:"column:notice_content;type:longblob" json:"noticeContent"`
	Status        string `gorm:"column:status;size:1;default:0" json:"status"`
	TenantID      int    `gorm:"column:tenant_id;default:0" json:"-"` // 多租户隔离列
	types.SysBaseEntity
}

func (SysNotice) TableName() string { return "sys_notice" }
