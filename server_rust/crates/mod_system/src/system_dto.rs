use serde::{Deserialize, Serialize};
use validator::Validate;

use qadmin_core::pagination::PaginationParams;
use qadmin_core::tree::HasParentId;

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ConfigListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub config_name: Option<String>,
  pub config_key: Option<String>,
  pub config_type: Option<String>,
  pub params: Option<qadmin_core::pagination::TimeRangeParams>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateConfigBody {
  #[validate(length(min = 1, max = 100, message = "配置名称长度应为1-100"))]
  pub config_name: String,
  #[validate(length(min = 1, max = 100, message = "配置键名长度应为1-100"))]
  pub config_key: String,
  #[validate(length(min = 1, max = 500, message = "配置键值长度应为1-500"))]
  pub config_value: String,
  pub config_type: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateConfigBody {
  pub config_id: i64,
  pub config_name: Option<String>,
  pub config_key: Option<String>,
  pub config_value: Option<String>,
  pub config_type: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DeptListQuery {
  pub dept_name: Option<String>,
  pub status: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateDeptBody {
  pub parent_id: Option<i64>,
  #[validate(length(min = 1, max = 30, message = "部门名称长度应为1-30"))]
  pub dept_name: String,
  pub order_num: Option<i32>,
  pub leader: Option<String>,
  pub phone: Option<String>,
  pub email: Option<String>,
  pub status: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateDeptBody {
  pub dept_id: i64,
  pub parent_id: Option<i64>,
  pub dept_name: Option<String>,
  pub order_num: Option<i32>,
  pub leader: Option<String>,
  pub phone: Option<String>,
  pub email: Option<String>,
  pub status: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct DeptTreeItem {
  pub dept_id: i64,
  pub parent_id: i64,
  pub dept_name: String,
  pub order_num: i32,
  pub leader: Option<String>,
  pub phone: Option<String>,
  pub email: Option<String>,
  pub status: String,
  pub create_time: chrono::NaiveDateTime,
}

impl HasParentId for DeptTreeItem {
  fn id(&self) -> i64 {
    self.dept_id
  }
  fn parent_id(&self) -> i64 {
    self.parent_id
  }
}

// treeselect 下拉用的精简节点: {id, label, children}
#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct DeptSelectNode {
  pub id: i64,
  pub label: String,
  pub parent_id: i64,
}

impl HasParentId for DeptSelectNode {
  fn id(&self) -> i64 {
    self.id
  }
  fn parent_id(&self) -> i64 {
    self.parent_id
  }
}

// roleDeptTreeselect 响应
#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct RoleDeptTreeselectData {
  pub depts: Vec<qadmin_core::tree::TreeNode<DeptSelectNode>>,
  pub checked_keys: Vec<i64>,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct DeptListItem {
  pub dept_id: i64,
  pub parent_id: i64,
  pub dept_name: String,
  pub order_num: i32,
  pub leader: Option<String>,
  pub phone: Option<String>,
  pub email: Option<String>,
  pub status: String,
  pub del_flag: String,
  pub create_time: chrono::NaiveDateTime,
  pub update_time: chrono::NaiveDateTime,
  pub create_by: Option<String>,
  pub update_by: Option<String>,
  pub remark: Option<String>,
}

impl DeptListItem {
  pub fn from_model(dept: crate::entities::sys_dept::Model) -> Self {
    Self {
      dept_id: dept.dept_id,
      parent_id: dept.parent_id.unwrap_or(0),
      dept_name: dept.dept_name,
      order_num: dept.order_num,
      leader: dept.leader,
      phone: dept.phone,
      email: dept.email,
      status: dept.status,
      del_flag: dept.del_flag,
      create_time: dept.create_time,
      update_time: dept.update_time,
      create_by: dept.create_by,
      update_by: dept.update_by,
      remark: dept.remark,
    }
  }
}

// ========== dict_type ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DictTypeListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub dict_name: Option<String>,
  pub dict_type: Option<String>,
  pub status: Option<String>,
  pub params: Option<qadmin_core::pagination::TimeRangeParams>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateDictTypeBody {
  #[validate(length(min = 1, max = 100, message = "字典名称长度应为1-100"))]
  pub dict_name: String,
  #[validate(length(min = 1, max = 100, message = "字典类型长度应为1-100"))]
  pub dict_type: String,
  pub status: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateDictTypeBody {
  pub dict_id: i64,
  pub dict_name: Option<String>,
  pub dict_type: Option<String>,
  pub status: Option<String>,
  pub remark: Option<String>,
}

// ========== dict_data ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DictDataListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub dict_type: Option<String>,
  pub dict_label: Option<String>,
  pub status: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateDictDataBody {
  #[validate(length(min = 1, max = 100, message = "字典类型不能为空"))]
  pub dict_type: String,
  #[validate(length(min = 1, max = 100, message = "字典标签不能为空"))]
  pub dict_label: String,
  #[validate(length(min = 1, max = 100, message = "字典键值不能为空"))]
  pub dict_value: String,
  pub dict_sort: Option<i32>,
  pub css_class: Option<String>,
  pub list_class: Option<String>,
  pub is_default: Option<String>,
  pub status: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateDictDataBody {
  pub dict_code: i64,
  pub dict_type: Option<String>,
  pub dict_label: Option<String>,
  pub dict_value: Option<String>,
  pub dict_sort: Option<i32>,
  pub css_class: Option<String>,
  pub list_class: Option<String>,
  pub is_default: Option<String>,
  pub status: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct MenuListQuery {
  pub menu_name: Option<String>,
  pub status: Option<String>,
  pub visible: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateMenuBody {
  #[validate(length(min = 1, max = 50, message = "菜单名称长度应为1-50"))]
  pub menu_name: String,
  pub parent_id: Option<i64>,
  pub order_num: Option<i32>,
  pub path: Option<String>,
  pub component: Option<String>,
  pub query: Option<String>,
  pub is_frame: Option<i32>,
  pub is_cache: Option<i32>,
  pub menu_type: Option<String>,
  pub visible: Option<String>,
  pub status: Option<String>,
  pub perms: Option<String>,
  pub icon: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateMenuBody {
  pub menu_id: i64,
  pub menu_name: Option<String>,
  pub parent_id: Option<i64>,
  pub order_num: Option<i32>,
  pub path: Option<String>,
  pub component: Option<String>,
  pub query: Option<String>,
  pub is_frame: Option<i32>,
  pub is_cache: Option<i32>,
  pub menu_type: Option<String>,
  pub visible: Option<String>,
  pub status: Option<String>,
  pub perms: Option<String>,
  pub icon: Option<String>,
  pub remark: Option<String>,
}

// 用于树构建
#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct MenuTreeItem {
  pub menu_id: i64,
  pub menu_name: String,
  pub parent_id: i64,
  pub order_num: i32,
  pub path: Option<String>,
  pub component: Option<String>,
  pub query: Option<String>,
  pub is_frame: Option<i32>,
  pub is_cache: Option<i32>,
  pub menu_type: String,
  pub visible: String,
  pub status: String,
  pub perms: Option<String>,
  pub icon: Option<String>,
  pub create_time: chrono::NaiveDateTime,
}

impl HasParentId for MenuTreeItem {
  fn id(&self) -> i64 {
    self.menu_id
  }
  fn parent_id(&self) -> i64 {
    self.parent_id
  }
}

// treeselect 下拉用的精简节点: {id, label, children}
#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct MenuSelectNode {
  pub id: i64,
  pub label: String,
  pub parent_id: i64,
}

impl HasParentId for MenuSelectNode {
  fn id(&self) -> i64 {
    self.id
  }
  fn parent_id(&self) -> i64 {
    self.parent_id
  }
}

// roleMenuTreeselect 响应
#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct RoleMenuTreeselectData {
  pub menus: Vec<qadmin_core::tree::TreeNode<MenuSelectNode>>,
  pub checked_keys: Vec<i64>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct NoticeListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub notice_title: Option<String>,
  pub notice_type: Option<String>,
  pub status: Option<String>,
  pub create_by: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateNoticeBody {
  #[validate(length(min = 1, max = 50, message = "通知标题长度应为1-50"))]
  pub notice_title: String,
  #[validate(length(min = 1, message = "通知类型不能为空"))]
  pub notice_type: String,
  pub notice_content: Option<String>,
  pub status: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateNoticeBody {
  pub notice_id: i64,
  pub notice_title: Option<String>,
  pub notice_type: Option<String>,
  pub notice_content: Option<String>,
  pub status: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PostListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub post_code: Option<String>,
  pub post_name: Option<String>,
  pub status: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreatePostBody {
  #[validate(length(min = 1, max = 64, message = "岗位编码长度应为1-64"))]
  pub post_code: String,
  #[validate(length(min = 1, max = 50, message = "岗位名称长度应为1-50"))]
  pub post_name: String,
  pub post_sort: Option<i32>,
  pub status: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdatePostBody {
  pub post_id: i64,
  pub post_code: Option<String>,
  pub post_name: Option<String>,
  pub post_sort: Option<i32>,
  pub status: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct RoleListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub role_name: Option<String>,
  pub role_key: Option<String>,
  pub status: Option<String>,
  pub params: Option<qadmin_core::pagination::TimeRangeParams>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateRoleBody {
  #[validate(length(min = 1, max = 30, message = "角色名称长度应为1-30"))]
  pub role_name: String,
  #[validate(length(min = 1, max = 100, message = "权限标识长度应为1-100"))]
  pub role_key: String,
  pub role_sort: Option<i32>,
  pub data_scope: Option<String>,
  pub status: Option<String>,
  pub remark: Option<String>,
  pub menu_ids: Option<Vec<i64>>,
  pub menu_check_strictly: Option<bool>,
  pub dept_check_strictly: Option<bool>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateRoleBody {
  pub role_id: i64,
  pub role_name: Option<String>,
  pub role_key: Option<String>,
  pub role_sort: Option<i32>,
  pub data_scope: Option<String>,
  pub status: Option<String>,
  pub remark: Option<String>,
  pub menu_ids: Option<Vec<i64>>,
  pub menu_check_strictly: Option<bool>,
  pub dept_check_strictly: Option<bool>,
}

// 分配数据权限
#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct DataScopeBody {
  pub role_id: i64,
  pub data_scope: String,
  pub dept_ids: Option<Vec<i64>>,
  pub dept_check_strictly: Option<bool>,
}

// 改变角色状态
#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct RoleChangeStatusBody {
  pub role_id: i64,
  pub status: String,
}

// 角色下的用户列表查询
#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct AllocatedListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub role_id: i64,
  pub user_name: Option<String>,
  pub phonenumber: Option<String>,
}

// 单个取消用户角色授权
#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CancelAuthUserBody {
  pub role_id: i64,
  pub user_id: i64,
}

// 批量取消/授权用户角色
#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CancelAllAuthUserQuery {
  pub role_id: i64,
  // 逗号分隔的 user_id 字符串
  pub user_ids: String,
}

// 用户列表简要信息（allocated/unallocated 返回）
#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct AllocatedUserItem {
  pub user_id: i64,
  pub user_name: String,
  pub nick_name: String,
  pub email: Option<String>,
  pub phonenumber: Option<String>,
  pub status: String,
  pub create_time: chrono::NaiveDateTime,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UserListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub user_name: Option<String>,
  pub nick_name: Option<String>,
  pub status: Option<String>,
  pub phonenumber: Option<String>,
  pub dept_id: Option<i64>,
  pub params: Option<qadmin_core::pagination::TimeRangeParams>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateUserBody {
  #[validate(length(min = 1, max = 30, message = "用户名长度应为1-30"))]
  pub user_name: String,
  #[validate(length(min = 1, max = 30, message = "昵称长度应为1-30"))]
  pub nick_name: String,
  #[validate(length(min = 1, message = "密码不能为空"))]
  pub password: String,
  pub email: Option<String>,
  pub phonenumber: Option<String>,
  pub sex: Option<String>,
  pub dept_id: Option<i64>,
  pub status: Option<String>,
  pub allow_multi_session: Option<i8>,
  pub remark: Option<String>,
  pub role_ids: Option<Vec<i64>>,
  pub post_ids: Option<Vec<i64>>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateUserBody {
  pub user_id: i64,
  pub nick_name: Option<String>,
  pub email: Option<String>,
  pub phonenumber: Option<String>,
  pub sex: Option<String>,
  pub dept_id: Option<i64>,
  pub status: Option<String>,
  pub allow_multi_session: Option<i8>,
  pub remark: Option<String>,
  pub role_ids: Option<Vec<i64>>,
  pub post_ids: Option<Vec<i64>>,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct UserDetailResult {
  pub user: serde_json::Value,
  pub role_ids: Vec<i64>,
  pub post_ids: Vec<i64>,
  pub roles: Vec<serde_json::Value>,
  pub posts: Vec<serde_json::Value>,
}

// 获取岗位和角色选项（新增/编辑弹窗）
#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct PostAndRoleResult {
  pub posts: Vec<serde_json::Value>,
  pub roles: Vec<serde_json::Value>,
}

// 获取个人资料
#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ProfileResult {
  pub user: serde_json::Value,
  pub post_group: String,
  pub role_group: String,
}

// 更新个人资料
#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UpdateProfileBody {
  pub nick_name: Option<String>,
  pub phonenumber: Option<String>,
  pub email: Option<String>,
  pub sex: Option<String>,
}

// 更改自己的密码
#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateSelfPwdBody {
  #[validate(length(min = 1, message = "旧密码不能为空"))]
  pub old_password: String,
  #[validate(length(min = 1, message = "新密码不能为空"))]
  pub new_password: String,
}

// 管理员重置密码
#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct ResetPwdBody {
  pub user_id: i64,
  #[validate(length(min = 1, message = "密码不能为空"))]
  pub password: String,
}

// 查询用户被分配的角色
#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct AuthRoleResult {
  pub user: serde_json::Value,
  pub roles: Vec<serde_json::Value>,
}

// 给用户分配角色（Query 参数）
#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UpdateAuthRoleQuery {
  pub user_id: i64,
  pub role_ids: String,
}

// 更改用户状态
#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UserChangeStatusBody {
  pub user_id: i64,
  pub status: String,
}

const MIN_PAGE_SIZE_I32: i32 = qadmin_core::pagination::MIN_PAGE_SIZE as i32;
const MAX_PAGE_SIZE_I32: i32 = qadmin_core::pagination::MAX_PAGE_SIZE as i32;

// 保存分页偏好（某位置选择的 pageSize）
#[derive(Debug, Deserialize, Validate)]
pub struct UpdatePaginationPrefBody {
  #[validate(length(min = 1, max = 100, message = "key长度应为1-100"))]
  pub key: String,
  #[validate(range(min = MIN_PAGE_SIZE_I32, max = MAX_PAGE_SIZE_I32, message = "size应为1-1000"))]
  pub size: i32,
}
