import Vapor

// 用户管理控制器（system/user）。薄壳：解析参数 + 权限守卫 + dataScope + 调用 UserService。
// 端点路径/权限串逐字对齐 NestJS sys_user.controller.ts。
// 路由具体声明顺序：固定子路径(list/profile/...)先于 :userId 通配，避免 'list' 被当作 userId。
struct UserController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "user")

        group.grouped(RequiresPermissions(["system:user:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["system:user:add", "system:user:edit"])).get(use: getPostAndRole)
        // 个人中心：登录即可（无权限串），须声明在 :userId 通配前，避免 'profile' 被当 userId
        group.get("profile", use: profile)
        group.grouped(RepeatSubmit()).put("profile", use: updateProfile)
        group.grouped(RepeatSubmit()).put("profile", "updatePwd", use: updateSelfPwd)
        group.grouped(RepeatSubmit()).on(.POST, "profile", "avatar", body: .collect(maxSize: "24mb"), use: avatar)
        group.grouped(RequiresPermissions(["system:user:query"])).get("authRole", ":userId", use: authRole)
        group.grouped(RequiresPermissions(["system:user:edit"]), RepeatSubmit()).put("authRole", use: updateAuthRole)
        group.grouped(RequiresPermissions(["system:user:resetPwd"]), RepeatSubmit()).put("resetPwd", use: resetPwd)
        group.grouped(RequiresPermissions(["system:user:edit"]), RepeatSubmit()).put("changeStatus", use: changeStatus)
        group.grouped(RequiresPermissions(["system:user:query"])).get(":userId", use: one)
        group.grouped(RequiresPermissions(["system:user:add"]), RepeatSubmit()).post(use: add)
        group.grouped(RequiresPermissions(["system:user:edit"]), RepeatSubmit()).put(use: update)
        group.grouped(RequiresPermissions(["system:user:remove"])).delete(":userIds", use: delete)
    }

    // 分页列表（dataScope 作用于目标用户）
    func list(_ req: Request) async throws -> PageResponse<SysUserVO> {
        let dto = try req.query.decode(ReqSysUserList.self)
        let dataScopeSql = try await AuthzService.buildDataScope(req, userAlias: "sys_user")
            .replacingOccurrences(of: "sys_user.", with: "`user`.")
        let (rows, total) = try await UserService.list(req, dto, dataScopeSql: dataScopeSql)
        return PageResponse(rows: rows, total: total)
    }

    // 新增/编辑选项（岗位 + 角色下拉）
    func getPostAndRole(_ req: Request) async throws -> DataResponse<PostAndRoleVO> {
        let posts = try await UserService.listAllPosts(req)
        let roles = try await UserService.listAllRoles(req)
        return DataResponse(PostAndRoleVO(posts: posts, roles: roles))
    }

    // 通过 id 查用户（含岗位/角色 id + 下拉）
    func one(_ req: Request) async throws -> DataResponse<UserDetailVO> {
        guard let userId = req.parameters.get("userId", as: Int.self) else { throw apiError("参数错误") }
        let scope = try await AuthzService.buildDataScope(req, deptAlias: "d", userAlias: "u")
        let info = try await UserService.userAllInfo(req, userId: userId, dataScopeSql: scope)
        let posts = try await UserService.listAllPosts(req)
        let roles = try await UserService.listAllRoles(req)
        return DataResponse(UserDetailVO(user: info.user, postIds: info.postIds, roleIds: info.roleIds, posts: posts, roles: roles))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysUser.self)
        try await UserService.addUser(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    // 个人中心：本人信息（含 user.posts/user.roles 明细）+ 岗位/角色名拼接（对齐 NestJS profile 返回 { user, postGroup, roleGroup }）
    func profile(_ req: Request) async throws -> DataResponse<ProfileVO> {
        let userId = try req.requireUser().userId
        let info = try await UserService.userAllInfo(req, userId: userId, selfProfile: true)
        let postGroup = (info.user?.posts ?? []).map { $0.postName }.joined(separator: "、")
        let roleGroup = (info.user?.roles ?? []).map { $0.roleName }.joined(separator: "、")
        return DataResponse(ProfileVO(user: info.user, postGroup: postGroup, roleGroup: roleGroup))
    }

    // 更改本人信息（昵称/手机/邮箱/性别）
    func updateProfile(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqUpdataSelf.self)
        let userId = try req.requireUser().userId
        try await UserService.updateProfile(req, userId: userId, nickName: dto.nickName, phonenumber: dto.phonenumber, email: dto.email, sex: dto.sex)
        return OkResponse()
    }

    // 更改本人密码（校验旧密码 + 失效登录态）
    func updateSelfPwd(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqUpdateSelfPwd.self)
        let userId = try req.requireUser().userId
        try await UserService.updateSelfPwd(req, userId: userId, oldPassword: dto.oldPassword, newPassword: dto.newPassword)
        return OkResponse()
    }

    // 上传头像：multipart avatarfile，落盘后把 /upload 路径写入本人 avatar，返回 data:{ imgUrl }
    func avatar(_ req: Request) async throws -> DataResponse<AvatarVO> {
        struct Form: Content { var avatarfile: File }
        let form = try req.content.decode(Form.self)
        var data = form.avatarfile.data
        let bytes = data.readBytes(length: data.readableBytes) ?? []
        let mime = form.avatarfile.contentType?.serialize() ?? "application/octet-stream"
        try LocalUpload.validate(originalName: form.avatarfile.filename, size: bytes.count)
        let url = try LocalUpload.save(content: bytes, originalName: form.avatarfile.filename, mime: mime)
        let userId = try req.requireUser().userId
        try await UserService.updateProfile(req, userId: userId, avatar: url)
        return DataResponse(AvatarVO(imgUrl: url))
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqUpdateSysUser.self)
        try await UserService.updateUser(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func delete(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("userIds") else { throw apiError("参数错误") }
        let userIds = raw.split(separator: ",").compactMap { Int($0) }
        try await UserService.delete(req, userIds: userIds, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func resetPwd(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqResetPwd.self)
        try await UserService.resetPwd(req, userId: dto.userId, password: dto.password, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func changeStatus(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqUserChangeStatus.self)
        try await UserService.changeStatus(req, userId: dto.userId, status: dto.status, operatorName: try await req.operatorName())
        return OkResponse()
    }

    // 查询用户已分配角色 + 全部角色（标记 flag）
    func authRole(_ req: Request) async throws -> DataResponse<AuthRoleVO> {
        guard let userId = req.parameters.get("userId", as: Int.self) else { throw apiError("参数错误") }
        let result = try await UserService.authRole(req, userId: userId)
        return DataResponse(AuthRoleVO(user: result.user, roles: result.roles))
    }

    // 给用户分配角色（roleIds csv，query 提交，对齐 NestJS @Query()）
    func updateAuthRole(_ req: Request) async throws -> OkResponse {
        let dto = try req.query.decode(ReqUpdateAuthRole.self)
        let roleIds = dto.roleIds.split(separator: ",").compactMap { Int($0) }
        try await UserService.updateAuthRole(req, userId: dto.userId, roleIds: roleIds, operatorName: try await req.operatorName())
        return OkResponse()
    }
}

// 选项响应（getPostAndRole）
struct PostAndRoleVO: Content {
    var posts: [SysPostVO]
    var roles: [SysRoleVO]
}

// 用户详情响应（one）
struct UserDetailVO: Content {
    var user: SysUserVO?
    var postIds: [Int]
    var roleIds: [Int]
    var posts: [SysPostVO]
    var roles: [SysRoleVO]
}

// authRole 响应
struct AuthRoleVO: Content {
    var user: SysUserVO?
    var roles: [SysRoleVO]
}

// 个人中心响应（profile）
struct ProfileVO: Content {
    var user: SysUserVO?
    var postGroup: String
    var roleGroup: String
}

// 头像上传响应（avatar）
struct AvatarVO: Content {
    var imgUrl: String
}
