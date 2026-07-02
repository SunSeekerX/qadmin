import Vapor

// RBAC 管理请求 DTO（对齐 NestJS system.dto.ts user/role/menu/dept 相关 DTO）。
// 列表查询走 req.query.decode；新增/编辑走 req.content.decode（JSON body）。
// 字段名对齐前端提交，可选字段用 Optional。
// 注：跨模块共用的 Paginated 协议 + ParamsDto 已抽到 Core/Pagination.swift。

// ========== 用户 ==========

struct ReqSysUserList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var userName: String?
    var phonenumber: String?
    var status: String?
    var deptId: Int?
    var params: ParamsDto?
}

struct ReqAddSysUser: Content {
    var userName: String
    var nickName: String
    var password: String?
    var email: String?
    var phonenumber: String?
    var sex: String?
    var status: String?
    var remark: String?
    var deptId: Int?
    var postIds: [Int]?
    var roleIds: [Int]?
}

struct ReqUpdateSysUser: Content {
    var userId: Int
    var userName: String?
    var nickName: String?
    var email: String?
    var phonenumber: String?
    var sex: String?
    var status: String?
    var remark: String?
    var deptId: Int?
    var postIds: [Int]?
    var roleIds: [Int]?
}

struct ReqResetPwd: Content {
    var userId: Int
    var password: String
}

struct ReqUserChangeStatus: Content {
    var userId: Int
    var status: String
}

struct ReqUpdateAuthRole: Content {
    var userId: Int
    var roleIds: String   // csv
}

// 更改个人信息（昵称/手机/邮箱/性别；avatar 由头像上传内部填，不接受外部传入）。对齐 NestJS ReqSysUpdataSelfDto
struct ReqUpdataSelf: Content {
    var nickName: String?
    var phonenumber: String?
    var email: String?
    var sex: String?
}

// 更改个人密码（旧密码校验 + 新密码）。对齐 NestJS ReqSysUpdateSelfPwd
struct ReqUpdateSelfPwd: Content {
    var oldPassword: String
    var newPassword: String
}

// ========== 角色 ==========

struct ReqSysRoleList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var roleName: String?
    var roleKey: String?
    var status: String?
    var params: ParamsDto?
}

struct ReqAddSysRole: Content {
    var roleId: Int?       // 编辑时带
    var roleName: String
    var roleKey: String
    var roleSort: Int
    var status: String
    var dataScope: String?
    var menuCheckStrictly: Bool?
    var deptCheckStrictly: Bool?
    var remark: String?
    var menuIds: [Int]?
}

struct ReqRoleDataScope: Content {
    var roleId: Int
    var dataScope: String?
    var deptCheckStrictly: Bool?
    var deptIds: [Int]?
}

struct ReqRoleChangeStatus: Content {
    var roleId: Int
    var status: String
}

struct ReqAllocatedList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var roleId: Int
    var userName: String?
    var phonenumber: String?
}

struct ReqRoleCancel: Content {
    var roleId: Int
    var userId: Int
}

struct ReqRoleCancelAll: Content {
    var roleId: Int
    var userIds: String   // csv
}

// ========== 菜单 ==========

struct ReqSysMenuList: Content {
    var menuName: String?
    var status: String?
}

struct ReqAddSysMenu: Content {
    var menuId: Int?       // 编辑时带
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
    var parentId: Int?
    var remark: String?
}

// ========== 部门 ==========

struct ReqSysDeptList: Content {
    var deptName: String?
    var status: String?
}

struct ReqAddSysDept: Content {
    var deptId: Int?       // 编辑时带
    var deptName: String
    var orderNum: Int
    var leader: String?
    var phone: String?
    var email: String?
    var status: String
    var parentId: Int?
    var remark: String?
}

// ========== 参数配置 ==========

struct ReqSysConfigList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var configName: String?
    var configKey: String?
    var configType: String?
    var params: ParamsDto?
}

struct ReqAddSysConfig: Content {
    var configId: Int?     // 编辑时带
    var configName: String
    var configKey: String
    var configValue: String
    var configType: String?
    var remark: String?
}

// ========== 字典 ==========

struct ReqSysDictTypeList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var dictName: String?
    var dictType: String?
    var status: String?
    var params: ParamsDto?
}

struct ReqAddSysDictType: Content {
    var dictId: Int?       // 编辑时带
    var dictName: String
    var dictType: String
    var status: String?
    var remark: String?
}

struct ReqSysDictDataList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var dictType: String
    var dictLabel: String?
    var status: String?
}

struct ReqAddSysDictData: Content {
    var dictCode: Int?     // 编辑时带
    var dictSort: Int?
    var dictLabel: String
    var dictValue: String
    var cssClass: String?
    var listClass: String?
    var isDefault: String?
    var status: String?
    var dictType: String
    var remark: String?
}

// ========== 岗位 ==========

struct ReqSysPostList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var postCode: String?
    var postName: String?
    var status: String?
}

struct ReqAddSysPost: Content {
    var postId: Int?       // 编辑时带
    var postCode: String
    var postName: String
    var postSort: Int
    var status: String
    var remark: String?
}

// ========== 通知公告 ==========

struct ReqSysNoticeList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var noticeTitle: String?
    var createBy: String?
    var noticeType: String?
}

struct ReqAddSysNotice: Content {
    var noticeId: Int?     // 编辑时带
    var noticeTitle: String
    var noticeType: String
    var noticeContent: String?
    var status: String?
    var remark: String?
}

// ========== 租户 ==========

struct ReqSysTenantList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var name: String?
    var status: String?
}

struct ReqAddSysTenant: Content {
    var name: String
    var contactName: String?
    var contactMobile: String?
    var website: String?
    var status: String?
    var packageId: Int
    var expireTime: String?
    var accountCount: Int?
    var remark: String?
    var username: String
    var password: String
}

struct ReqUpdateSysTenant: Content {
    var tenantId: Int
    var name: String
    var contactName: String?
    var contactMobile: String?
    var website: String?
    var status: String?
    var packageId: Int
    var expireTime: String?
    var accountCount: Int?
    var remark: String?
}

struct ReqRegisterSysTenant: Content {
    var uuid: String
    var code: String
    var name: String
    var contactName: String?
    var contactMobile: String?
    var username: String
    var password: String
}

// ========== 租户套餐 ==========

struct ReqSysPackageList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var name: String?
    var status: String?
}

struct ReqAddSysPackage: Content {
    var packageId: Int?    // 编辑时带
    var name: String
    var status: String?
    var menuIds: [Int]
    var remark: String?
}

// ========== 分页偏好 ==========

struct ReqUpdatePaginationPref: Content {
    var key: String
    var size: Int
}
