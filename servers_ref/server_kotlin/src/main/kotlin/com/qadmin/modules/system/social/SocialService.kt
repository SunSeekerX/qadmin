package com.qadmin.modules.system.social

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.ApiException
import org.slf4j.LoggerFactory
import org.springframework.http.MediaType
import org.springframework.stereotype.Service
import org.springframework.util.LinkedMultiValueMap
import org.springframework.web.client.RestClient
import java.net.URLEncoder
import java.nio.charset.StandardCharsets

// 社交登录服务（对齐 NestJS SocialService）。
// 客户端配置 CRUD（type 查重）+ social_user/bind 查询解绑 + OAuth2 授权/换 token/拉用户信息。
// QueryWrapper 用字符串列名（与 Post/Config 一致）。OAuth 外部调用用 RestClient 最简实现。
@Service
class SocialService(
    private val clientMapper: SocialClientMapper,
    private val socialUserMapper: SocialUserMapper,
    private val bindMapper: SocialUserBindMapper,
    private val objectMapper: ObjectMapper,
) {
    private val log = LoggerFactory.getLogger(javaClass)
    private val restClient: RestClient = RestClient.create()

    // ========== 客户端配置 ==========

    // 分页查询客户端（create_time 升序，对齐 NestJS order）
    fun clientList(dto: SocialClientListDto): Pair<List<SocialClientEntity>, Long> {
        val page: Page<SocialClientEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.asc("create_time"))
        val result = clientMapper.selectPage(page, buildClientWrapper(dto))
        return result.records to result.total
    }

    private fun buildClientWrapper(dto: SocialClientListDto): QueryWrapper<SocialClientEntity> {
        val wrapper = QueryWrapper<SocialClientEntity>()
        if (!dto.name.isNullOrBlank()) wrapper.like("name", dto.name)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        return wrapper
    }

    fun findClientById(id: Int): SocialClientEntity? = clientMapper.selectById(id)

    // 按平台类型查重（排除自身）
    private fun findClientByType(type: String?): SocialClientEntity? {
        if (type.isNullOrBlank()) return null
        return clientMapper.selectOne(QueryWrapper<SocialClientEntity>().eq("type", type).last("limit 1"))
    }

    // 新增客户端（type 查重）
    fun addClient(client: SocialClientEntity) {
        if (client.type.isNullOrBlank()) throw ApiException("平台类型不能为空")
        if (findClientByType(client.type) != null) throw ApiException("平台类型已存在，请更换")
        client.id = null
        clientMapper.insert(client)
    }

    // 修改客户端（改了 type 时查重，排除自身；clientSecret 留空或全星号时保持原值不覆盖）
    fun updateClient(client: SocialClientEntity) {
        val exist = client.id?.let { findClientById(it) } ?: throw ApiException("客户端配置不存在")
        if (!client.type.isNullOrBlank() && client.type != exist.type && findClientByType(client.type) != null) {
            throw ApiException("平台类型已存在，请更换")
        }
        // 出参已打码：clientSecret 留空或回传全星号时保持原值不覆盖（对齐 NestJS isMaskedOrEmpty）
        if (client.clientSecret.isNullOrBlank() || client.clientSecret!!.all { it == '*' }) {
            client.clientSecret = exist.clientSecret
        }
        clientMapper.updateById(client)
    }

    // 物理删除（批量）
    fun deleteClient(ids: List<Int>) {
        if (ids.isEmpty()) return
        clientMapper.deleteByIds(ids)
    }

    // ========== 社交用户 / 绑定 ==========

    // 我的社交绑定列表（按 user_id）
    fun myBinds(userId: Int): List<SocialUserBindEntity> =
        bindMapper.selectList(QueryWrapper<SocialUserBindEntity>().eq("user_id", userId))

    // 解绑（按 user_id + client_type 物理删除）
    fun unbind(userId: Int, type: String) {
        bindMapper.delete(
            QueryWrapper<SocialUserBindEntity>().eq("user_id", userId).eq("client_type", type),
        )
    }

    // 绑定第三方账号到当前用户（已绑他人则拒绝，已绑自己则幂等返回）
    fun bind(userId: Int, type: String, code: String, redirectUri: String) {
        val social = exchangeUser(type, code, redirectUri)
        val exist = bindMapper.selectOne(
            QueryWrapper<SocialUserBindEntity>().eq("client_type", type).eq("social_user_id", social.id).last("limit 1"),
        )
        if (exist != null && exist.userId != userId) throw ApiException("该社交账号已绑定其他用户")
        if (exist != null) return
        val bind = SocialUserBindEntity().apply {
            this.userId = userId
            this.clientType = type
            this.socialUserId = social.id
        }
        bindMapper.insert(bind)
    }

    // 社交登录：换取社交用户并解析其绑定的后台用户编号，未绑定返回 null
    fun resolveLoginUser(type: String, code: String, redirectUri: String): Int? {
        val social = exchangeUser(type, code, redirectUri)
        val bind = bindMapper.selectOne(
            QueryWrapper<SocialUserBindEntity>().eq("client_type", type).eq("social_user_id", social.id).last("limit 1"),
        )
        return bind?.userId
    }

    // ========== OAuth2 流程 ==========

    // 取启用中的客户端配置
    private fun getClient(type: String): SocialClientEntity {
        val client = clientMapper.selectOne(
            QueryWrapper<SocialClientEntity>().eq("type", type).eq("status", "0").last("limit 1"),
        )
        return client ?: throw ApiException("社交平台[$type]未配置或已停用")
    }

    // 构建授权跳转地址（拼 client_id/redirect_uri/response_type/scope/state）
    fun buildAuthorizeUrl(type: String, redirectUri: String, state: String?): String {
        val client = getClient(type)
        val query = listOf(
            "client_id" to (client.clientId ?: ""),
            "redirect_uri" to redirectUri,
            "response_type" to "code",
            "scope" to (client.scope ?: ""),
            "state" to (state ?: ""),
        ).joinToString("&") { (k, v) -> "$k=${enc(v)}" }
        return "${client.authorizeUrl}?$query"
    }

    // 授权码换 token 再取用户信息，upsert 社交用户（标准 OAuth2 流程，走 RestClient）
    // 外部平台返回结构差异较大，解析失败处记 log + 抛业务异常引导排查
    fun exchangeUser(type: String, code: String, redirectUri: String): SocialUserEntity {
        val client = getClient(type)
        val accessToken = requestAccessToken(client, code, redirectUri)
        val userInfo = requestUserInfo(client, accessToken)

        val openid = (userInfo[client.openidField ?: "id"] ?: "").toString()
        if (openid.isBlank()) throw ApiException("获取社交用户标识失败")
        val nickname = (userInfo[client.nicknameField ?: "name"] ?: "").toString()
        val avatar = (userInfo[client.avatarField ?: "avatar_url"] ?: "").toString()
        val rawInfo = runCatching { objectMapper.writeValueAsString(userInfo) }.getOrDefault("{}")

        val exist = socialUserMapper.selectOne(
            QueryWrapper<SocialUserEntity>().eq("client_type", type).eq("openid", openid).last("limit 1"),
        )
        if (exist != null) {
            exist.nickname = nickname
            exist.avatar = avatar
            exist.rawInfo = rawInfo
            socialUserMapper.updateById(exist)
            return exist
        }
        val social = SocialUserEntity().apply {
            this.clientType = type
            this.openid = openid
            this.nickname = nickname
            this.avatar = avatar
            this.rawInfo = rawInfo
        }
        socialUserMapper.insert(social)
        return social
    }

    // 用授权码换 access_token（POST form-urlencoded，对齐 NestJS）
    private fun requestAccessToken(client: SocialClientEntity, code: String, redirectUri: String): String {
        val form = LinkedMultiValueMap<String, String>().apply {
            add("client_id", client.clientId ?: "")
            add("client_secret", client.clientSecret ?: "")
            add("code", code)
            add("grant_type", "authorization_code")
            add("redirect_uri", redirectUri)
        }
        val json: Map<String, Any?> = try {
            restClient.post()
                .uri(client.tokenUrl ?: "")
                .contentType(MediaType.APPLICATION_FORM_URLENCODED)
                .accept(MediaType.APPLICATION_JSON)
                .body(form)
                .retrieve()
                .body(Map::class.java) as? Map<String, Any?> ?: emptyMap()
        } catch (e: Exception) {
            log.warn("[social] 换取访问令牌失败 type=${client.type} url=${client.tokenUrl}", e)
            throw ApiException("获取访问令牌失败")
        }
        val accessToken = json["access_token"]?.toString()
        if (accessToken.isNullOrBlank()) throw ApiException("获取访问令牌失败")
        return accessToken
    }

    // 用 access_token 拉用户信息（GET Bearer，对齐 NestJS）
    private fun requestUserInfo(client: SocialClientEntity, accessToken: String): Map<String, Any?> {
        return try {
            restClient.get()
                .uri(client.userInfoUrl ?: "")
                .header("Authorization", "Bearer $accessToken")
                .accept(MediaType.APPLICATION_JSON)
                .retrieve()
                .body(Map::class.java) as? Map<String, Any?> ?: emptyMap()
        } catch (e: Exception) {
            log.warn("[social] 拉取用户信息失败 type=${client.type} url=${client.userInfoUrl}", e)
            throw ApiException("获取社交用户信息失败")
        }
    }

    private fun enc(v: String): String = URLEncoder.encode(v, StandardCharsets.UTF_8)
}
