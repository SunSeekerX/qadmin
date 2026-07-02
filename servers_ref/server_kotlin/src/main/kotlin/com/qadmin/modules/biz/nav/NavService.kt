package com.qadmin.modules.biz.nav

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import org.springframework.stereotype.Service
import java.net.URI
import java.net.http.HttpClient
import java.net.http.HttpRequest
import java.net.http.HttpResponse
import java.time.Duration

// 导航服务（对标 NestJS NavService）。分类/网站均含完整审计列，审计列由 MetaObjectHandler 自动填充。
// 全部物理删除：删分类时级联删其下网站（程序关联，无外键）。
@Service
class NavService(
    private val categoryMapper: NavCategoryMapper,
    private val websiteMapper: NavWebsiteMapper,
) {
    companion object {
        private val COLOR_REGEX = Regex("^#[0-9A-Fa-f]{6}$")
        private val URL_PROTOCOL_REGEX = Regex("^([a-z][a-z0-9+.-]*):/{1,2}", RegexOption.IGNORE_CASE)
    }

    // ========== 分类 ==========

    // 分页查询分类（sort/create_time 升序，对齐 NestJS order）
    fun listCategories(dto: NavCategoryListDto): Pair<List<NavCategoryEntity>, Long> {
        val page: Page<NavCategoryEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) {
            page.addOrder(OrderItem.asc("sort"))
            page.addOrder(OrderItem.asc("create_time"))
        }
        val result = categoryMapper.selectPage(page, QueryWrapper())
        return result.records to result.total
    }

    // 分类详情（不存在则抛错，对齐 NestJS NotFoundException）
    fun getCategoryById(id: Int): NavCategoryEntity =
        categoryMapper.selectById(id) ?: throw ApiException("分类ID $id 不存在")

    // 新增分类（sort 缺省 0）
    fun createCategory(dto: CreateNavCategoryDto): NavCategoryEntity {
        val name = dto.name ?: throw ApiException("分类名称不能为空")
        if (name.length !in 2..50) throw ApiException("分类名称长度必须在2-50个字符之间")
        val entity = NavCategoryEntity().apply {
            this.name = name
            sort = dto.sort ?: 0
            remark = dto.remark
        }
        categoryMapper.insert(entity)
        return entity
    }

    // 修改分类（对标 NestJS Object.assign：读出整行，只覆盖 body 提供的字段，绝不接受 id/审计列）
    fun updateCategory(id: Int, dto: UpdateNavCategoryDto): NavCategoryEntity {
        val exist = getCategoryById(id)
        dto.name?.let {
            if (it.length !in 2..50) throw ApiException("分类名称长度必须在2-50个字符之间")
            exist.name = it
        }
        dto.sort?.let { exist.sort = it }
        dto.remark?.let { exist.remark = it }
        categoryMapper.updateById(exist)
        return getCategoryById(id)
    }

    // 删除单个分类（级联删其下网站）
    fun deleteCategory(id: Int) {
        getCategoryById(id)
        websiteMapper.delete(QueryWrapper<NavWebsiteEntity>().eq("categoryId", id))
        categoryMapper.deleteById(id)
    }

    // 批量删除分类（级联删其下网站）
    fun deleteCategoryByIds(ids: List<Int>) {
        if (ids.isEmpty()) return
        websiteMapper.delete(QueryWrapper<NavWebsiteEntity>().`in`("categoryId", ids))
        categoryMapper.deleteByIds(ids)
    }

    // ========== 网站 ==========

    // 网站详情（不存在则抛错）
    fun getWebsiteById(id: Int): NavWebsiteEntity =
        websiteMapper.selectById(id) ?: throw ApiException("网站ID $id 不存在")

    // 全量网站列表（不分页，sort 升序，对标 NestJS getWebsites）
    fun getWebsites(): List<NavWebsiteEntity> =
        websiteMapper.selectList(QueryWrapper<NavWebsiteEntity>().orderByAsc("sort"))

    // 分类下网站列表（不分页，sort 升序，对标 NestJS getWebsitesByCategory）
    fun getWebsitesByCategory(categoryId: Int): List<NavWebsiteEntity> =
        websiteMapper.selectList(QueryWrapper<NavWebsiteEntity>().eq("categoryId", categoryId).orderByAsc("sort"))

    // 分页查询某分类下的网站（sort/create_time 升序）
    fun listWebsitesByCategory(categoryId: Int, dto: NavWebsiteListDto): Pair<List<NavWebsiteEntity>, Long> {
        val page: Page<NavWebsiteEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) {
            page.addOrder(OrderItem.asc("sort"))
            page.addOrder(OrderItem.asc("create_time"))
        }
        val result = websiteMapper.selectPage(page, QueryWrapper<NavWebsiteEntity>().eq("categoryId", categoryId))
        return result.records to result.total
    }

    // 新增网站（先校验分类存在，sort 缺省 0）
    fun createWebsite(dto: CreateNavWebsiteDto): NavWebsiteEntity {
        val name = dto.name ?: throw ApiException("网站名称不能为空")
        if (name.length !in 2..100) throw ApiException("网站名称长度必须在2-100个字符之间")
        dto.description?.let {
            if (it.length !in 2..200) throw ApiException("网站描述长度必须在2-200个字符之间")
        }
        val url = dto.url ?: throw ApiException("网站链接不能为空")
        if (!isValidUrl(url)) throw ApiException("请输入有效的URL地址")
        dto.color?.let {
            if (it.length != 7) throw ApiException("颜色代码长度必须为7个字符")
            if (!COLOR_REGEX.matches(it)) throw ApiException("颜色代码格式不正确，例如: #FF0000")
        }
        val categoryId = dto.categoryId ?: throw ApiException("分类ID不能为空")
        getCategoryById(categoryId)
        val entity = NavWebsiteEntity().apply {
            this.name = name
            description = dto.description ?: ""
            this.url = url
            color = dto.color
            sort = dto.sort ?: 0
            this.categoryId = categoryId
            remark = dto.remark
        }
        websiteMapper.insert(entity)
        return entity
    }

    // 修改网站（对标 NestJS Object.assign：读出整行，只覆盖 body 提供的字段；若改分类先校验存在；绝不接受 id/审计列）
    fun updateWebsite(id: Int, dto: UpdateNavWebsiteDto): NavWebsiteEntity {
        val exist = getWebsiteById(id)
        dto.name?.let {
            if (it.length !in 2..100) throw ApiException("网站名称长度必须在2-100个字符之间")
            exist.name = it
        }
        dto.description?.let {
            if (it.length > 200) throw ApiException("网站描述长度必须在2-200个字符之间")
            exist.description = it
        }
        dto.url?.let {
            if (!isValidUrl(it)) throw ApiException("请输入有效的URL地址")
            exist.url = it
        }
        dto.color?.let {
            if (it.length != 7) throw ApiException("颜色代码长度必须为7个字符")
            if (!COLOR_REGEX.matches(it)) throw ApiException("颜色代码格式不正确，例如: #FF0000")
            exist.color = it
        }
        dto.sort?.let { exist.sort = it }
        dto.categoryId?.let { getCategoryById(it); exist.categoryId = it }
        dto.remark?.let { exist.remark = it }
        websiteMapper.updateById(exist)
        return getWebsiteById(id)
    }

    // 删除单个网站
    fun deleteWebsite(id: Int) {
        getWebsiteById(id)
        websiteMapper.deleteById(id)
    }

    // 批量删除网站
    fun deleteWebsiteByIds(ids: List<Int>) {
        if (ids.isEmpty()) return
        websiteMapper.deleteByIds(ids)
    }

    // ========== 聚合 ==========

    // 前端导航页数据：分类 + 其下网站，均按 sort 升序（对标 NestJS getFullNavData）
    fun getFullNavData(): List<Map<String, Any?>> {
        val categories = categoryMapper.selectList(QueryWrapper<NavCategoryEntity>().orderByAsc("sort"))
        val websites = websiteMapper.selectList(QueryWrapper<NavWebsiteEntity>().orderByAsc("sort"))
        return categories.map { category ->
            mapOf(
                "id" to category.id,
                "name" to category.name,
                "sort" to category.sort,
                "items" to websites
                    .filter { it.categoryId == category.id }
                    .map { website ->
                        mapOf(
                            "id" to website.id,
                            "name" to website.name,
                            "description" to website.description,
                            "url" to website.url,
                            "color" to website.color,
                            "sort" to website.sort,
                        )
                    },
            )
        }
    }

    // 更新排序（type=category|website）
    fun updateSort(type: String, id: Int, sort: Int) {
        if (type == "category") {
            categoryMapper.updateById(NavCategoryEntity().apply { this.id = id; this.sort = sort })
        } else {
            websiteMapper.updateById(NavWebsiteEntity().apply { this.id = id; this.sort = sort })
        }
    }

    // 网站图标（对标 NestJS getFavicon：取 host 拼 google favicon，解析失败返回空串）
    fun getFavicon(url: String?): String =
        try {
            URI(url).host?.let { "https://www.google.com/s2/favicons?domain=$it&sz=64" } ?: ""
        } catch (e: Exception) {
            ""
        }

    // 检查URL是否有效（用户输入，系统边界：拦截 SSRF + 5s 超时 + 不跟随重定向，对标 NestJS checkUrl）
    fun checkUrl(url: String): Boolean {
        return try {
            val target = URI(url).toURL()
            if (isSsrfHost(target.host)) return false
            val client = HttpClient.newBuilder()
                .followRedirects(HttpClient.Redirect.NEVER)
                .connectTimeout(Duration.ofSeconds(5))
                .build()
            val request = HttpRequest.newBuilder()
                .uri(URI(url))
                .method("HEAD", HttpRequest.BodyPublishers.noBody())
                .timeout(Duration.ofSeconds(5))
                .build()
            val response = client.send(request, HttpResponse.BodyHandlers.discarding())
            response.statusCode() in 200..299
        } catch (e: Exception) {
            false
        }
    }

    // SSRF 字面量黑名单（对标 NestJS isBlockedSsrfHost，不做 DNS 解析）
    // [人工决策-2026-06-15 11:57:21] 轻量防护：字面量黑名单+超时，已知残留见 NestJS 注释
    private fun isSsrfHost(hostname: String): Boolean {
        val host = hostname.lowercase().trimStart('[').trimEnd(']')
        if (host == "localhost" || host == "::1" || host.endsWith(".local") || host.endsWith(".internal")) return true
        val m = Regex("^(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})$").matchEntire(host) ?: return false
        val a = m.groupValues[1].toInt()
        val b = m.groupValues[2].toInt()
        if (a == 0 || a == 127 || a == 10) return true
        if (a == 172 && b in 16..31) return true
        if (a == 192 && b == 168) return true
        if (a == 169 && b == 254) return true
        return false
    }

    private fun isValidUrl(url: String): Boolean {
        if (url.isBlank() || url.length >= 2083 || url.startsWith("mailto:")) return false
        if (url.any { it.isWhitespace() || it == '<' || it == '>' || it == '\\' }) return false

        var rest = url
        val protocolMatch = URL_PROTOCOL_REGEX.find(rest)
        if (protocolMatch != null) {
            val protocol = protocolMatch.groupValues[1].lowercase()
            if (protocol !in listOf("http", "https", "ftp")) return false
            rest = rest.removePrefix(protocolMatch.value)
            if (rest.isEmpty()) return false
        } else if (Regex("^([a-z][a-z0-9+.-]*):/?/?", RegexOption.IGNORE_CASE).containsMatchIn(rest)) {
            return false
        }

        rest = rest.substringBefore('#').substringBefore('?').substringBefore('/')
        if (rest.isEmpty()) return false
        if ('@' in rest) {
            rest = rest.substringAfterLast('@')
            if (rest.isEmpty()) return false
        }

        var hostname = rest
        val portMatch = Regex(":(\\d+)$").find(hostname)
        if (portMatch != null) {
            val port = portMatch.groupValues[1].toIntOrNull() ?: return false
            if (port !in 1..65535) return false
            hostname = hostname.removeSuffix(portMatch.value)
        }
        if (hostname.isEmpty()) return false
        if (Regex("^\\d{1,3}(?:\\.\\d{1,3}){3}$").matches(hostname)) return true
        if (hostname.length > 253) return false

        val labels = hostname.split('.')
        if (labels.size < 2) return false
        for (label in labels) {
            if (label.isEmpty() || label.length > 63) return false
            if (!Regex("^[a-zA-Z0-9\\u00A1-\\uFFFF-]+$").matches(label)) return false
            if (label.startsWith('-') || label.endsWith('-')) return false
        }
        val tld = labels.last()
        if (tld.length < 2 || tld.any { it.isDigit() }) return false
        return true
    }
}
