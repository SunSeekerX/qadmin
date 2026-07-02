package com.qadmin.modules.login

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.ApiException
import com.qadmin.common.Crypto
import com.qadmin.config.AppProps
import com.qadmin.modules.monitor.log.LogininforEntity
import com.qadmin.modules.monitor.log.LogininforMapper
import com.qadmin.modules.system.RelationMapper
import com.qadmin.modules.system.i18n.BizErrors
import com.qadmin.modules.system.dept.DeptMapper
import com.qadmin.modules.system.menu.MenuMapper
import com.qadmin.modules.system.post.PostEntity
import com.qadmin.modules.system.post.PostMapper
import com.qadmin.modules.system.role.RoleEntity
import com.qadmin.modules.system.role.RoleMapper
import com.qadmin.modules.system.tenant.TenantMapper
import com.qadmin.modules.system.user.UserEntity
import com.qadmin.modules.system.user.UserMapper
import com.qadmin.security.JwtService
import com.qadmin.shared.LuaScripts
import com.qadmin.shared.RedisKeys
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.ScanOptions
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.data.redis.core.script.DefaultRedisScript
import org.springframework.stereotype.Service
import java.time.Duration
import java.time.LocalDateTime
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter

// 登录与鉴权核心（对齐 NestJS login.service + auth.service，结构模板 Go auth_service）。
// 承载：登录签发、getInfo 权限缓存、getRouters 路由树、logout。
@Service
class AuthService(
    private val userMapper: UserMapper,
    private val roleMapper: RoleMapper,
    private val deptMapper: DeptMapper,
    private val menuMapper: MenuMapper,
    private val postMapper: PostMapper,
    private val relationMapper: RelationMapper,
    private val logininforMapper: LogininforMapper,
    private val tenantMapper: TenantMapper,
    private val jwt: JwtService,
    private val redis: StringRedisTemplate,
    private val appProps: AppProps,
    private val objectMapper: ObjectMapper,
) {
    private val log = LoggerFactory.getLogger(javaClass)
    private val versionSeedScript = DefaultRedisScript(LuaScripts.VERSION_SEED, String::class.java)
    private val dateTimeFmt = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss")

    private val tokenTtl: Duration get() = Duration.ofSeconds(appProps.tokenPeriod)

    // ========== 验证码 ==========

    // 生成算术验证码，答案存 Redis，返回平铺 map（前端 v-html 渲染 res.img）
    fun captchaImage(): Map<String, Any?> {
        val uuid = Crypto.nanoid(21)
        val captcha = CaptchaHelper.create()
        redis.opsForValue().set(RedisKeys.captchaImg(uuid), captcha.answer, RedisKeys.TTL_CAPTCHA)
        return mapOf("img" to captcha.svg, "uuid" to uuid, "captchaEnabled" to true)
    }

    // 按 IP 失败计数判断是否需要验证码（>=3 强制）
    fun captchaRequired(ip: String): Boolean {
        val count = redis.opsForValue().get(RedisKeys.adminLoginAttempts(ip))?.toIntOrNull() ?: 0
        return count >= 3
    }

    // ========== 登录 ==========

    // 登录核心：失败计数门控验证码 + 校验密码 + 签发会话 + 缓存权限 + 写在线/登录日志，返回 jwt
    fun login(
        username: String,
        password: String,
        uuid: String?,
        code: String?,
        ip: String,
        userAgent: String?,
    ): String {
        if (username.isBlank()) throw ApiException("用户名不能为空", 500)
        if (password.isBlank()) throw ApiException("密码不能为空", 500)

        val failKey = RedisKeys.adminLoginAttempts(ip)
        val failCount = redis.opsForValue().get(failKey)?.toIntOrNull() ?: 0

        // 失败 >=3 次强制校验验证码（大小写不敏感，校验后删除）
        if (failCount >= 3) {
            if (uuid.isNullOrBlank() || code.isNullOrBlank()) throw ApiException("请输入验证码", 500)
            val captchaKey = RedisKeys.captchaImg(uuid)
            val stored = redis.opsForValue().get(captchaKey)
            redis.delete(captchaKey)
            if (stored == null || !stored.equals(code, ignoreCase = true)) {
                throw BizErrors.bizError("CAPTCHA_ERROR")
            }
        }

        val user = userMapper.selectByUserName(username)
            ?: throw loginFail(failKey, username, ip, userAgent, "USER_PASSWORD_ERROR")
        if (user.status == "1") throw loginFail(failKey, username, ip, userAgent, "USER_DISABLED")

        if (!Crypto.checkBcrypt(password, user.password)) {
            throw loginFail(failKey, username, ip, userAgent, "USER_PASSWORD_ERROR")
        }

        // 校验所属租户有效（对齐 NestJS LocalStrategy validTenant）：停用/过期租户用户不得登录。
        // 必须先于清失败计数：租户无效属于失败登录，不应把 captcha 门槛清零。
        validTenant(user.tenantId ?: 0)

        // 登录成功，清失败计数
        redis.delete(failKey)

        val userId = user.userId!!
        val sessionId = Crypto.sessionId()
        val pv = ensureVersion(userId)
        val tenantId = user.tenantId ?: 0
        val jwtToken = jwt.sign(userId, pv, sessionId, tenantId)

        val multiSession = (user.allowMultiSession ?: 0) == 1 || appProps.isDemoEnv
        if (multiSession) {
            // 多会话：清残留单会话 key，token 入 Set
            redis.delete(RedisKeys.adminToken(userId))
            val tokensKey = RedisKeys.adminTokens(userId)
            redis.opsForSet().add(tokensKey, jwtToken)
            redis.expire(tokensKey, tokenTtl)
        } else {
            // 单会话：清该用户所有 online session + 旧 token，再写新单 token
            clearOnlineSessions(userId)
            redis.opsForValue().set(RedisKeys.adminToken(userId), jwtToken, tokenTtl)
        }

        // 加载权限缓存（写 7 个 admin:* key）
        val deptName = loadAndCachePermissions(userId)

        // 写在线会话
        writeOnlineSession(userId, user, jwtToken, sessionId, ip, userAgent, deptName)

        // 写登录日志（成功）
        writeLoginLog(username, ip, userAgent, "0", "登录成功")

        return jwtToken
    }

    // 登录失败：递增 IP 失败计数(EXPIRE 1h) + 写失败日志，返回业务异常（bizCode 映射语义码，msg 按当前 locale 渲染）
    private fun loginFail(
        failKey: String,
        username: String,
        ip: String,
        userAgent: String?,
        bizCode: String,
    ): ApiException {
        val n = redis.opsForValue().increment(failKey)
        if (n != null) redis.expire(failKey, RedisKeys.TTL_LOGIN_ATTEMPT)
        val ex = BizErrors.bizError(bizCode)
        writeLoginLog(username, ip, userAgent, "1", ex.message ?: bizCode)
        return ex
    }

    // 写登录日志（日志表不继承 BaseEntity，时间手设 UTC）
    private fun writeLoginLog(username: String, ip: String, userAgent: String?, status: String, msg: String) {
        try {
            val entity = LogininforEntity().apply {
                userName = username
                ipaddr = ip
                loginLocation = UserAgentParser.loginLocation(ip)
                browser = UserAgentParser.browser(userAgent)
                os = UserAgentParser.os(userAgent)
                this.status = status
                this.msg = msg
                loginTime = LocalDateTime.now(ZoneOffset.UTC)
            }
            logininforMapper.insert(entity)
        } catch (e: Exception) {
            log.warn("写登录日志失败 user=$username ip=$ip")
            println(e.stackTraceToString())
        }
    }

    // 密码版本 seed-if-absent（Lua SET NX '1' 再 GET），并发安全
    private fun ensureVersion(userId: Int): Int {
        val result = redis.execute(versionSeedScript, listOf(RedisKeys.adminVersion(userId)), "1")
        val version = result?.toIntOrNull()
        if (version == null || version < 1) {
            redis.opsForValue().set(RedisKeys.adminVersion(userId), "1")
            return 1
        }
        return version
    }

    // 写在线会话 JSON（字段对齐 Go OnlineInfo / NestJS online user）
    private fun writeOnlineSession(
        userId: Int,
        user: UserEntity,
        jwtToken: String,
        sessionId: String,
        ip: String,
        userAgent: String?,
        deptName: String,
    ) {
        val onlineKey = RedisKeys.adminOnlineSession(userId, sessionId)
        val info = linkedMapOf<String, Any?>(
            "tokenId" to onlineKey,
            "userName" to (user.userName ?: ""),
            "browser" to UserAgentParser.browser(userAgent),
            "os" to UserAgentParser.os(userAgent),
            "ipaddr" to ip,
            "loginLocation" to UserAgentParser.loginLocation(ip),
            "loginTime" to LocalDateTime.now(ZoneOffset.UTC).format(dateTimeFmt),
            "deptName" to deptName,
            "sessionId" to sessionId,
            "jwtToken" to jwtToken,
        )
        redis.opsForValue().set(onlineKey, objectMapper.writeValueAsString(info), RedisKeys.TTL_ADMIN_ONLINE)
    }

    // ========== 权限缓存 ==========

    // 从 DB 加载角色/权限/部门，写 7 个 admin:* 缓存 key，返回 deptName（供 login 写在线会话复用）
    fun loadAndCachePermissions(userId: Int): String {
        val user = userMapper.selectById(userId) ?: throw BizErrors.bizError("USER_INFO_CHANGED")
        val roles = roleMapper.selectRolesByUserId(userId)
        val roleKeys = roles.mapNotNull { it.roleKey }
        val isAdmin = roleKeys.contains("admin")
        val permissions = when {
            isAdmin -> listOf("*:*:*")
            roles.isEmpty() -> emptyList()
            else -> menuMapper.selectPermsByRoleIds(roles.mapNotNull { it.roleId })
        }
        // 角色对象数组（供 DataScope 使用：roleId/roleKey/dataScope）
        val roleObjs = roles.map {
            mapOf("roleId" to it.roleId, "roleKey" to it.roleKey, "dataScope" to it.dataScope)
        }

        val deptId = user.deptId
        var deptName = ""
        if (deptId != null) {
            deptName = deptMapper.selectById(deptId)?.deptName ?: ""
        }

        val ttl = tokenTtl
        val v = redis.opsForValue()
        v.set(RedisKeys.adminName(userId), user.userName ?: "", ttl)
        v.set(RedisKeys.adminNickName(userId), user.nickName ?: "", ttl)
        v.set(RedisKeys.adminPermissions(userId), objectMapper.writeValueAsString(permissions), ttl)
        v.set(RedisKeys.adminRoleKeys(userId), objectMapper.writeValueAsString(roleKeys), ttl)
        v.set(RedisKeys.adminRoles(userId), objectMapper.writeValueAsString(roleObjs), ttl)
        if (deptId != null) {
            v.set(RedisKeys.adminDeptId(userId), deptId.toString(), ttl)
            v.set(RedisKeys.adminDeptName(userId), deptName, ttl)
        }
        log.debug("[AuthService] cached perms uid={} roles={}", userId, roleKeys)
        return deptName
    }

    // ========== getInfo 返回体 ==========

    // getInfo 返回体：先写缓存，再组装 {permissions, roles(roleKeys), user(脱敏)}
    fun getInfo(userId: Int): Map<String, Any?> {
        loadAndCachePermissions(userId)
        val user = userMapper.selectById(userId) ?: throw BizErrors.bizError("USER_INFO_CHANGED")
        val roles = roleMapper.selectRolesByUserId(userId)
        val roleKeys = roles.mapNotNull { it.roleKey }
        val isAdmin = roleKeys.contains("admin")
        val permissions = when {
            isAdmin -> listOf("*:*:*")
            roles.isEmpty() -> emptyList()
            else -> menuMapper.selectPermsByRoleIds(roles.mapNotNull { it.roleId })
        }

        // 用户对象（脱敏：selectById 已排除 password/salt）
        val userMap = userToMap(user)

        // dept 对象
        val deptId = user.deptId
        userMap["dept"] = if (deptId != null) deptMapper.selectById(deptId)?.let { deptToMap(it) } else null

        // posts 对象数组（程序关联：取 postIds 再批量查 post）
        val postIds = relationMapper.selectPostIdsByUser(userId)
        val posts = if (postIds.isEmpty()) emptyList() else postMapper.selectBatchIds(postIds)
        userMap["posts"] = posts.map { postToMap(it) }

        // roles 完整对象数组
        userMap["roles"] = roles.map { roleToMap(it) }

        return mapOf(
            "permissions" to permissions,
            "roles" to roleKeys,
            "user" to userMap,
        )
    }

    private fun userToMap(u: UserEntity): LinkedHashMap<String, Any?> = linkedMapOf(
        "userId" to u.userId,
        "userName" to u.userName,
        "nickName" to u.nickName,
        "userType" to u.userType,
        "email" to u.email,
        "phonenumber" to u.phonenumber,
        "sex" to u.sex,
        "avatar" to u.avatar,
        "status" to u.status,
        "loginIp" to u.loginIp,
        "loginDate" to u.loginDate,
        "deptId" to u.deptId,
        "allowMultiSession" to u.allowMultiSession,
        "tenantId" to u.tenantId,
        "createTime" to u.createTime,
        "updateTime" to u.updateTime,
        "createBy" to u.createBy,
        "updateBy" to u.updateBy,
        "remark" to u.remark,
    )

    private fun deptToMap(d: com.qadmin.modules.system.dept.DeptEntity): Map<String, Any?> = mapOf(
        "deptId" to d.deptId,
        "parentDeptId" to d.parentDeptId,
        "deptName" to d.deptName,
        "orderNum" to d.orderNum,
        "leader" to d.leader,
        "phone" to d.phone,
        "email" to d.email,
        "status" to d.status,
        "delFlag" to d.delFlag,
        "mpath" to d.mpath,
        "createTime" to d.createTime,
        "updateTime" to d.updateTime,
        "createBy" to d.createBy,
        "updateBy" to d.updateBy,
        "remark" to d.remark,
    )

    private fun postToMap(p: PostEntity): Map<String, Any?> = mapOf(
        "postId" to p.postId,
        "postCode" to p.postCode,
        "postName" to p.postName,
        "postSort" to p.postSort,
        "status" to p.status,
        "createTime" to p.createTime,
        "updateTime" to p.updateTime,
        "createBy" to p.createBy,
        "updateBy" to p.updateBy,
        "remark" to p.remark,
    )

    private fun roleToMap(r: RoleEntity): Map<String, Any?> = mapOf(
        "roleId" to r.roleId,
        "roleName" to r.roleName,
        "roleKey" to r.roleKey,
        "roleSort" to r.roleSort,
        "dataScope" to r.dataScope,
        "menuCheckStrictly" to r.menuCheckStrictly,
        "deptCheckStrictly" to r.deptCheckStrictly,
        "status" to r.status,
        "delFlag" to r.delFlag,
        "createTime" to r.createTime,
        "updateTime" to r.updateTime,
        "createBy" to r.createBy,
        "updateBy" to r.updateBy,
        "remark" to r.remark,
    )

    // ========== getRouters ==========

    // 路由树：超管全量、普通用户按角色，再构树并转前端路由 VO
    fun getRouters(userId: Int): List<Map<String, Any?>> {
        val roles = roleMapper.selectRolesByUserId(userId)
        val roleKeys = roles.mapNotNull { it.roleKey }
        val isAdmin = roleKeys.contains("admin")
        if (!isAdmin && roles.isEmpty()) return emptyList()

        val menus = if (isAdmin) menuMapper.selectMenuTreeAll() else menuMapper.selectMenuTreeByUser(userId)
        if (menus.isEmpty()) return emptyList()

        return MenuRouterBuilder.build(menus)
    }

    // ========== 社交登录签发 ==========

    // 校验租户有效（对齐 NestJS TenantService.validTenant）：系统租户(0)始终合法；
    // 否则要求存在/未软删/未停用/未过期。账号密码登录与社交登录共用，防停用/过期租户用户拿到会话。
    private fun validTenant(tenantId: Int) {
        if (tenantId == SYSTEM_TENANT_ID) return
        val tenant = tenantMapper.selectById(tenantId)
        if (tenant == null || tenant.delFlag != "0") throw BizErrors.bizError("TENANT_NOT_EXIST")
        if (tenant.status == "1") throw BizErrors.bizError("TENANT_DISABLED", mapOf("name" to (tenant.name ?: "")))
        val expire = tenant.expireTime
        if (expire != null && expire.isBefore(LocalDateTime.now(ZoneOffset.UTC))) {
            throw BizErrors.bizError("TENANT_EXPIRED", mapOf("name" to (tenant.name ?: "")))
        }
    }

    // 社交登录直接签发 JWT（跳过密码/验证码），与 login() 共享会话写入逻辑
    fun issueTokenForUser(userId: Int, ip: String, userAgent: String?): String {
        val user = userMapper.selectById(userId) ?: throw ApiException("用户不存在", 401)
        if (user.status == "1") throw ApiException("账号已停用", 401)
        // 校验所属租户有效（对齐 NestJS issueTokenForSocial → validTenant），停用/过期租户不得继续拿会话
        validTenant(user.tenantId ?: 0)
        // 社交登录成功同样清该 IP 的失败计数，对齐 NestJS issueToken 共用成功路径，避免成功登录后 captcha 门槛残留
        redis.delete(RedisKeys.adminLoginAttempts(ip))

        val sessionId = Crypto.sessionId()
        val pv = ensureVersion(userId)
        val tenantId = user.tenantId ?: 0
        val jwtToken = jwt.sign(userId, pv, sessionId, tenantId)

        val multiSession = (user.allowMultiSession ?: 0) == 1 || appProps.isDemoEnv
        if (multiSession) {
            redis.delete(RedisKeys.adminToken(userId))
            val tokensKey = RedisKeys.adminTokens(userId)
            redis.opsForSet().add(tokensKey, jwtToken)
            redis.expire(tokensKey, tokenTtl)
        } else {
            clearOnlineSessions(userId)
            redis.opsForValue().set(RedisKeys.adminToken(userId), jwtToken, tokenTtl)
        }

        val deptName = loadAndCachePermissions(userId)
        writeOnlineSession(userId, user, jwtToken, sessionId, ip, userAgent, deptName)
        // 对齐普通登录：社交登录成功同样落一条成功登录日志，保证 logininfor 审计口径一致
        writeLoginLog(user.userName ?: userId.toString(), ip, userAgent, "0", "登录成功")
        return jwtToken
    }

    // ========== logout ==========

    // 登出：SREM 多会话 token + 比对删单会话 token + scan 删该用户当前 token 的 online session
    fun logout(token: String) {
        val userId = try {
            jwt.verify(token).getClaim("userId").asInt()
        } catch (e: Exception) {
            println(e.stackTraceToString())
            null
        } ?: return

        try {
            val removed = redis.opsForSet().remove(RedisKeys.adminTokens(userId), token) ?: 0
            if (removed == 0L) {
                val stored = redis.opsForValue().get(RedisKeys.adminToken(userId))
                if (stored == token) redis.delete(RedisKeys.adminToken(userId))
            }
            // 删该用户名下匹配当前 token 的 online session
            removeOnlineByToken(userId, token)
        } catch (e: Exception) {
            log.warn("登出清理失败 uid=$userId")
            println(e.stackTraceToString())
        }
    }

    // ========== Redis scan 辅助 ==========

    // 清该用户所有 online session（单会话登录时调用）
    private fun clearOnlineSessions(userId: Int) {
        scanKeys(RedisKeys.adminOnlinePattern(userId)).forEach { redis.delete(it) }
    }

    // 删匹配指定 token 的 online session
    private fun removeOnlineByToken(userId: Int, token: String) {
        for (key in scanKeys(RedisKeys.adminOnlinePattern(userId))) {
            val json = redis.opsForValue().get(key) ?: continue
            val node = try {
                objectMapper.readTree(json)
            } catch (e: Exception) {
                println(e.stackTraceToString())
                continue
            }
            if (node.path("jwtToken").asText() == token) {
                redis.delete(key)
                return
            }
        }
    }

    // SCAN 匹配 pattern 收集 key（禁用 KEYS）
    private fun scanKeys(pattern: String): List<String> {
        val keys = mutableListOf<String>()
        val options = ScanOptions.scanOptions().match(pattern).count(50).build()
        redis.scan(options).use { cursor ->
            while (cursor.hasNext()) keys.add(cursor.next())
        }
        return keys
    }

    companion object {
        // 系统租户编号（平台超管），租户校验始终放行
        private const val SYSTEM_TENANT_ID = 0
    }
}
