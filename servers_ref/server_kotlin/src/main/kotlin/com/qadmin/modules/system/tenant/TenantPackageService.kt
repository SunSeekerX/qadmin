package com.qadmin.modules.system.tenant

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import org.springframework.context.annotation.Lazy
import org.springframework.stereotype.Service

// 租户套餐服务（对标 NestJS TenantPackageService）。
// 软删 del_flag 由 MP 全局逻辑删除处理。menuIds 为 json 列(String 承载)。
// 编辑套餐菜单变化时级联更新该套餐下所有租户的角色权限；删除套餐前校验无租户在用，防悬空 package_id。
@Service
class TenantPackageService(
    private val packageMapper: TenantPackageMapper,
    @Lazy private val tenantService: TenantService,
) {

    // 分页查询（create_time 升序，对齐 NestJS order）
    fun list(dto: TenantPackageListDto): Pair<List<TenantPackageEntity>, Long> {
        val page: Page<TenantPackageEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.asc("create_time"))
        val result = packageMapper.selectPage(page, buildWrapper(dto))
        return result.records to result.total
    }

    private fun buildWrapper(dto: TenantPackageListDto): QueryWrapper<TenantPackageEntity> {
        val wrapper = QueryWrapper<TenantPackageEntity>()
        if (!dto.name.isNullOrBlank()) wrapper.like("name", dto.name)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        return wrapper
    }

    fun findById(packageId: Int): TenantPackageEntity? = packageMapper.selectById(packageId)

    // 启用套餐列表（新增/编辑租户时下拉用，create_time 升序）
    fun listEnabled(): List<TenantPackageEntity> =
        packageMapper.selectList(
            QueryWrapper<TenantPackageEntity>().eq("status", "0").orderByAsc("create_time"),
        )

    // 新增套餐（name 查重）
    fun create(pkg: TenantPackageEntity) {
        validNameDuplicate(pkg.name, null)
        pkg.packageId = null
        if (pkg.menuIds.isNullOrBlank()) pkg.menuIds = "[]"
        if (pkg.status == null) pkg.status = "0"
        pkg.delFlag = "0"
        packageMapper.insert(pkg)
    }

    // 修改套餐（name 查重，排除自身）；菜单变化时级联更新该套餐下所有租户的角色权限
    fun update(pkg: TenantPackageEntity) {
        val packageId = pkg.packageId ?: throw ApiException("缺少套餐编号")
        val old = findById(packageId) ?: throw ApiException("套餐不存在")
        validNameDuplicate(pkg.name, packageId)
        if (pkg.menuIds.isNullOrBlank()) pkg.menuIds = "[]"
        val menuChanged = normalizeMenuIds(old.menuIds) != normalizeMenuIds(pkg.menuIds)
        packageMapper.updateById(pkg)
        if (menuChanged) {
            val newMenuIds = parseMenuIds(pkg.menuIds)
            tenantService.onPackageMenuChange(packageId, newMenuIds)
        }
    }

    // 删除套餐：删除前校验无租户在用，防悬空 package_id（deleteById 即软删）
    fun delete(packageIds: List<Int>) {
        if (packageIds.isEmpty()) return
        for (packageId in packageIds) {
            val used = tenantService.countByPackageId(packageId)
            if (used > 0) {
                val pkg = findById(packageId)
                throw ApiException("套餐【${pkg?.name ?: packageId}】仍被 $used 个租户使用，无法删除")
            }
        }
        packageIds.forEach { packageMapper.deleteById(it) }
    }

    // 校验套餐名唯一（排除自身）
    private fun validNameDuplicate(name: String?, excludeId: Int?) {
        if (name.isNullOrBlank()) return
        val wrapper = QueryWrapper<TenantPackageEntity>().eq("name", name)
        if (excludeId != null) wrapper.ne("package_id", excludeId)
        if (packageMapper.selectCount(wrapper) > 0) throw ApiException("套餐名已存在，请更换")
    }

    // 解析 menuIds JSON 字符串 → 排序后的整数列表（用于变更检测与级联传入）
    private fun parseMenuIds(raw: String?): List<Int> =
        raw?.trim()?.removePrefix("[")?.removeSuffix("]")
            ?.split(",")?.mapNotNull { it.trim().toIntOrNull() }?.filter { it > 0 }
            ?: emptyList()

    // 规范化为排序 Set 字符串，用于比对菜单是否真正变化
    private fun normalizeMenuIds(raw: String?): String = parseMenuIds(raw).sorted().toString()
}
