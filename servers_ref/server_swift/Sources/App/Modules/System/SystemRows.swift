import Foundation
import Vapor

// DB 行映射 struct（Codable，SQLKit decode 用）。无 Fluent Model / 关系映射，表间关联由程序代码做。
// 列名通过 MySQLKit/SQLKit 的 snake_case → camelCase 解码约定映射（configure 中开启）。

// sys_user（登录链路所需列）
struct SysUserRow: Codable {
    var userId: Int
    var userName: String
    var nickName: String
    var password: String
    var salt: String
    var status: String
    var delFlag: String
    var deptDeptId: Int?
    var allowMultiSession: Int
    var avatar: String?
    var tenantId: Int
}

// 鉴权回源行（JWT 校验时复核 del_flag/status/tenant_id）
struct AuthRow: Codable {
    var userId: Int
    var status: String
    var delFlag: String
    var tenantId: Int
}

// sys_role
struct SysRoleRow: Codable {
    var roleId: Int
    var roleKey: String
    var roleName: String
    var dataScope: String
    var status: String
    var delFlag: String
    var tenantId: Int
}

// sys_dept（取部门名）
struct SysDeptRow: Codable {
    var deptId: Int
    var deptName: String
}

// sys_menu（路由树 / 权限标识）
struct SysMenuRow: Codable {
    var menuId: Int
    var parentId: Int       // ifnull(parent_menu_id, 0)
    var menuName: String
    var orderNum: Int
    var path: String
    var component: String?
    var query: String?
    var visible: String
    var status: String
    var perms: String?
    var icon: String
    var menuType: String
    var isFrame: Int
    var isCache: String
    var mpath: String
}

// sys_tenant（登录时校验租户存在/未停用/未过期）
struct SysTenantRow: Codable {
    var tenantId: Int
    var name: String
    var status: String
    var expireTime: Date?
    var delFlag: String
}

// ========== RBAC 管理用行/VO（既作 SQLKit 解码目标，又作响应体；列用 AS camelCase 对齐字段） ==========

// 部门简要（用户列表/详情里嵌套返回）
struct DeptBrief: Content {
    var deptId: Int
    var deptName: String
}

// 用户管理列表/详情行
struct SysUserVO: Content {
    var userId: Int
    var userName: String
    var nickName: String
    var email: String?
    var phonenumber: String?
    var sex: String
    var avatar: String?
    var status: String
    var deptId: Int?        // 来自 dept_dept_id
    var deptName: String?   // LEFT JOIN sys_dept 取得
    var createBy: String
    var createTime: Date?
    var remark: String?
    // 程序组装，非 DB 列；解码时该 key 缺省 → nil
    var dept: DeptBrief?
    // 程序组装的关联明细（对齐 NestJS userAllInfo 的 user.posts / user.roles，前端 consumer 读取）
    var posts: [SysPostVO]?
    var roles: [SysRoleVO]?
}

// 角色管理列表/详情/下拉行
struct SysRoleVO: Content {
    var roleId: Int
    var roleName: String
    var roleKey: String
    var roleSort: Int
    var dataScope: String?
    var menuCheckStrictly: Int?   // tinyint 0/1（前端按真值判断）
    var deptCheckStrictly: Int?
    var status: String
    var createBy: String?
    var createTime: Date?
    var remark: String?
    // authRole 接口标记用户是否拥有该角色
    var flag: Bool?
}

// 岗位下拉行（用户新增/编辑选项）
struct SysPostVO: Content {
    var postId: Int
    var postCode: String
    var postName: String
    var postSort: Int
    var status: String
}

// 菜单管理列表/详情行（含树形 children）
struct SysMenuVO: Content {
    var menuId: Int
    var parentId: Int       // ifnull(parent_menu_id, 0)
    var menuName: String
    var orderNum: Int
    var path: String?
    var component: String?
    var query: String?
    var isFrame: Int?
    var isCache: String?
    var menuType: String
    var visible: String?
    var status: String?
    var perms: String?
    var icon: String?
    var createTime: Date?
    var children: [SysMenuVO]?
}

// 部门管理列表/详情行（含树形 children）
struct SysDeptVO: Content {
    var deptId: Int
    var parentId: Int       // ifnull(parent_dept_id, 0)
    var deptName: String
    var orderNum: Int
    var leader: String?
    var phone: String?
    var email: String?
    var status: String
    var createTime: Date?
    var children: [SysDeptVO]?
}

// 树选择节点（菜单/部门 treeselect）
struct TreeNode: Content {
    var id: Int
    var label: String
    var children: [TreeNode]?
}

// ========== config/dict/post/notice/tenant/tenant_package 管理用行/VO ==========

// 参数配置行
struct SysConfigVO: Content {
    var configId: Int
    var configName: String
    var configKey: String
    var configValue: String
    var configType: String
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

// 字典类型行
struct SysDictTypeVO: Content {
    var dictId: Int
    var dictName: String
    var dictType: String
    var status: String
    var createBy: String?
    var createTime: Date?
    var remark: String?
}

// 字典数据行（dictType 程序回填，非 sys_dict_data 列）
struct SysDictDataVO: Content {
    var dictCode: Int
    var dictSort: Int
    var dictLabel: String
    var dictValue: String
    var cssClass: String?
    var listClass: String?
    var isDefault: String?
    var status: String
    var dictType: String?
    var createBy: String?
    var createTime: Date?
    var remark: String?
}

// 岗位行
struct SysPostFullVO: Content {
    var postId: Int
    var postCode: String
    var postName: String
    var postSort: Int
    var status: String
    var createBy: String?
    var createTime: Date?
    var remark: String?
}

// 通知公告行（列表不含正文，详情含 noticeContent）
struct SysNoticeVO: Content {
    var noticeId: Int
    var noticeTitle: String
    var noticeType: String
    var noticeContent: String?
    var status: String
    var createBy: String?
    var createTime: Date?
    var remark: String?
}

// 租户行
struct SysTenantVO: Content {
    var tenantId: Int
    var name: String
    var contactName: String?
    var contactMobile: String?
    var website: String?
    var contactUserId: Int?
    var status: String
    var packageId: Int
    var expireTime: Date?
    var accountCount: Int
    var createBy: String?
    var createTime: Date?
    var remark: String?
}

// 租户简要（登录下拉 / 套餐下拉）
struct SysTenantSimpleVO: Content {
    var tenantId: Int
    var name: String
}

// 租户套餐行（menuIds 为 JSON 列，单独解码）
struct SysPackageVO: Content {
    var packageId: Int
    var name: String
    var status: String
    var menuIds: [Int]
    var createBy: String?
    var createTime: Date?
    var remark: String?
}

struct SysPackageSimpleVO: Content {
    var packageId: Int
    var name: String
}

