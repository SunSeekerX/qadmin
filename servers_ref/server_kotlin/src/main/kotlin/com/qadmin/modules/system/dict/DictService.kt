package com.qadmin.modules.system.dict

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.ApiException
import com.qadmin.common.PageQuery
import com.qadmin.common.TimeUtil
import com.qadmin.shared.RedisKeys
import org.springframework.data.redis.core.ScanOptions
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Service
import java.time.LocalDateTime

// 字典类型 + 字典数据服务（对标 NestJS dict.service.ts、Go DictService）
// 缓存：字典数据按类型缓存到 L2 Redis(RedisKeys.sysDict)，改/删时 DEL 对应类型 key
@Service
class DictService(
    private val dictTypeMapper: DictTypeMapper,
    private val dictDataMapper: DictDataMapper,
    private val redis: StringRedisTemplate,
    private val json: ObjectMapper,
) {

    // ========== 字典类型 ==========

    // 分页查询字典类型
    fun listTypes(query: DictTypeListQuery): Pair<List<DictTypeEntity>, Long> {
        val page: Page<DictTypeEntity> = query.toPage()
        val wrapper = buildTypeWrapper(query)
        if (page.orders().isEmpty()) wrapper.orderByAsc("create_time")
        val result = dictTypeMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 导出用全量查询（最多 10000 条，对齐 Go Export）
    fun listTypesForExport(query: DictTypeListQuery): List<DictTypeEntity> {
        val wrapper = buildTypeWrapper(query).orderByAsc("create_time").last("limit 10000")
        return dictTypeMapper.selectList(wrapper)
    }

    private fun buildTypeWrapper(query: DictTypeListQuery): QueryWrapper<DictTypeEntity> {
        val wrapper = QueryWrapper<DictTypeEntity>()
        if (!query.dictName.isNullOrBlank()) wrapper.like("dict_name", query.dictName)
        if (!query.dictType.isNullOrBlank()) wrapper.like("dict_type", query.dictType)
        if (!query.status.isNullOrBlank()) wrapper.eq("status", query.status)
        if (!query.beginTime.isNullOrBlank()) wrapper.ge("create_time", TimeUtil.bizDayStartUtc(query.beginTime!!))
        if (!query.endTime.isNullOrBlank()) wrapper.lt("create_time", TimeUtil.bizNextDayStartUtc(query.endTime!!))
        return wrapper
    }

    // 所有字典类型（下拉选项）
    fun optionSelectTypes(): List<DictTypeEntity> =
        dictTypeMapper.selectList(QueryWrapper<DictTypeEntity>().orderByAsc("dict_id"))

    // 按 ID 获取字典类型
    fun getTypeById(dictId: Int): DictTypeEntity =
        dictTypeMapper.selectById(dictId) ?: throw ApiException("字典类型不存在")

    // 创建字典类型（dictType 编码唯一校验）
    fun createType(entity: DictTypeEntity) {
        if (findTypeByCode(entity.dictType, null) != null) throw ApiException("该字典类型已存在，请更换")
        dictTypeMapper.insert(entity)
    }

    // 更新字典类型
    fun updateType(entity: DictTypeEntity) {
        if (entity.dictId == null) throw ApiException("缺少字典编码")
        if (findTypeByCode(entity.dictType, entity.dictId) != null) throw ApiException("该字典类型已存在，请更换")
        dictTypeMapper.updateById(entity)
    }

    // 删除字典类型（存在字典数据时拒绝）
    fun deleteTypes(dictIds: List<Int>) {
        if (dictIds.isEmpty()) return
        val errorNames = mutableListOf<String>()
        for (dictId in dictIds) {
            val count = dictDataMapper.selectCount(QueryWrapper<DictDataEntity>().eq("dict_type_dict_id", dictId))
            if (count > 0) {
                val dictType = dictTypeMapper.selectById(dictId)
                if (dictType != null) errorNames.add(dictType.dictName ?: dictId.toString())
            }
        }
        if (errorNames.isNotEmpty()) throw ApiException("${errorNames.joinToString("、")}已分配,不能删除")
        dictTypeMapper.deleteBatchIds(dictIds)
        clearAllDictCache()
    }

    // 编码唯一校验：存在(排除自身)返回该实体
    private fun findTypeByCode(dictType: String?, excludeId: Int?): DictTypeEntity? {
        if (dictType.isNullOrBlank()) return null
        val wrapper = QueryWrapper<DictTypeEntity>().eq("dict_type", dictType)
        if (excludeId != null) wrapper.ne("dict_id", excludeId)
        return dictTypeMapper.selectOne(wrapper.last("LIMIT 1"))
    }

    // ========== 字典数据 ==========

    // 分页查询字典数据（dictType 有值时先解析 FK 再过滤）
    fun listData(query: DictDataListQuery): Pair<List<DictDataEntity>, Long> {
        val page: Page<DictDataEntity> = query.toPage()
        val wrapper = buildDataWrapper(query) ?: return emptyList<DictDataEntity>() to 0L
        if (page.orders().isEmpty()) wrapper.orderByAsc("dict_sort").orderByAsc("create_time")
        val result = dictDataMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 导出用全量查询（最多 10000 条，对齐 Go Export）
    fun listDataForExport(query: DictDataListQuery): List<DictDataEntity> {
        val wrapper = buildDataWrapper(query) ?: return emptyList()
        wrapper.orderByAsc("dict_sort").orderByAsc("create_time").last("limit 10000")
        return dictDataMapper.selectList(wrapper)
    }

    // 构建字典数据查询条件；类型不存在时返回 null（调用方按空结果处理，避免 inSql 拼接注入）
    private fun buildDataWrapper(query: DictDataListQuery): QueryWrapper<DictDataEntity>? {
        val wrapper = QueryWrapper<DictDataEntity>()
        if (!query.dictType.isNullOrBlank()) {
            val dictId = resolveDictTypeFkOrNull(query.dictType) ?: return null
            wrapper.eq("dict_type_dict_id", dictId)
        }
        if (!query.dictLabel.isNullOrBlank()) wrapper.like("dict_label", query.dictLabel)
        if (!query.status.isNullOrBlank()) wrapper.eq("status", query.status)
        return wrapper
    }

    // 按类型取启用字典项（缓存到 Redis，含 dictType 回填）
    fun listDataByType(dictType: String): List<DictDataEntity> {
        val cacheKey = RedisKeys.sysDict(dictType)
        val cached = redis.opsForValue().get(cacheKey)
        if (!cached.isNullOrBlank()) {
            return json.readValue(cached, Array<DictDataEntity>::class.java).toList()
        }
        val list = dictDataMapper.selectByDictType(dictType)
        redis.opsForValue().set(cacheKey, json.writeValueAsString(list), RedisKeys.TTL_DICT_CACHE)
        return list
    }

    // 按 dictCode 获取字典数据（回填 dictType 字符串供前端编辑）
    fun getDataByCode(dictCode: Int): DictDataView {
        val entity = dictDataMapper.selectById(dictCode) ?: throw ApiException("字典数据不存在")
        return DictDataView(entity, resolveDictTypeCode(entity.dictTypeId))
    }

    // 创建字典数据（前端传 dictType 字符串，转 FK；键值唯一校验）
    fun createData(input: DictDataInput) {
        val dictTypeId = resolveDictTypeFk(input.dictType)
        if (existsByValue(dictTypeId, input.dictValue, null)) throw ApiException("该数据键值已存在，请更换")
        val entity = input.toEntity(dictTypeId)
        dictDataMapper.insert(entity)
        evictByDictType(input.dictType)
    }

    // 更新字典数据
    fun updateData(input: DictDataInput) {
        val dictCode = input.dictCode ?: throw ApiException("缺少字典编码")
        val dictTypeId = resolveDictTypeFk(input.dictType)
        if (existsByValue(dictTypeId, input.dictValue, dictCode)) throw ApiException("该数据键值已存在，请更换")
        val entity = input.toEntity(dictTypeId)
        entity.dictCode = dictCode
        dictDataMapper.updateById(entity)
        evictByDictType(input.dictType)
    }

    // 删除字典数据
    fun deleteData(dictCodes: List<Int>) {
        if (dictCodes.isEmpty()) return
        val types = dictCodes.mapNotNull { dictDataMapper.selectById(it)?.dictTypeId }
            .mapNotNull { resolveDictTypeCode(it) }.toSet()
        dictDataMapper.deleteBatchIds(dictCodes)
        types.forEach { evictByDictType(it) }
    }

    // dictType 字符串 → FK（解析失败抛异常）
    private fun resolveDictTypeFk(dictType: String?): Int? {
        if (dictType.isNullOrBlank()) return null
        return resolveDictTypeFkOrNull(dictType) ?: throw ApiException("字典类型不存在: $dictType")
    }

    // dictType 字符串 → FK（不存在返回 null）
    private fun resolveDictTypeFkOrNull(dictType: String?): Int? {
        if (dictType.isNullOrBlank()) return null
        return dictTypeMapper.selectOne(
            QueryWrapper<DictTypeEntity>().eq("dict_type", dictType).last("LIMIT 1"),
        )?.dictId
    }

    // FK → dictType 字符串
    private fun resolveDictTypeCode(dictTypeId: Int?): String? {
        if (dictTypeId == null) return null
        return dictTypeMapper.selectById(dictTypeId)?.dictType
    }

    // 同类型下键值是否已存在(排除自身)
    private fun existsByValue(dictTypeId: Int?, dictValue: String?, excludeCode: Int?): Boolean {
        if (dictTypeId == null || dictValue.isNullOrBlank()) return false
        val wrapper = QueryWrapper<DictDataEntity>()
            .eq("dict_type_dict_id", dictTypeId)
            .eq("dict_value", dictValue)
        if (excludeCode != null) wrapper.ne("dict_data", excludeCode)
        return dictDataMapper.selectCount(wrapper) > 0
    }

    // ========== 缓存 ==========

    // 改/删某类型时 DEL 对应 key
    private fun evictByDictType(dictType: String?) {
        if (!dictType.isNullOrBlank()) redis.delete(RedisKeys.sysDict(dictType))
    }

    // 刷新缓存：scan 删除 qadmin:sys:dict:*
    fun refreshCache() = clearAllDictCache()

    private fun clearAllDictCache() {
        val keys = scanKeys(RedisKeys.sysDict("*"))
        if (keys.isNotEmpty()) redis.delete(keys)
    }

    // SCAN 游标遍历收集匹配 key（禁用 KEYS）
    private fun scanKeys(pattern: String): List<String> {
        val result = ArrayList<String>()
        val options = ScanOptions.scanOptions().match(pattern).count(100).build()
        redis.scan(options).use { cursor ->
            while (cursor.hasNext()) result.add(cursor.next())
        }
        return result
    }
}

// ========== DTO / 视图 ==========

// 字典类型列表查询
class DictTypeListQuery : PageQuery() {
    var dictName: String? = null
    var dictType: String? = null
    var status: String? = null
    var beginTime: String? = null
    var endTime: String? = null
}

// 字典数据列表查询
class DictDataListQuery : PageQuery() {
    var dictType: String? = null
    var dictLabel: String? = null
    var status: String? = null
}

// 字典数据入参（前端用 dictType 字符串而非 FK）
class DictDataInput {
    var dictCode: Int? = null
    var dictSort: Int? = 0
    var dictLabel: String? = null
    var dictValue: String? = null
    var cssClass: String? = null
    var listClass: String? = null
    var isDefault: String? = "N"
    var status: String? = "0"
    var remark: String? = null
    var dictType: String? = null

    fun toEntity(dictTypeId: Int?): DictDataEntity {
        val e = DictDataEntity()
        e.dictSort = dictSort
        e.dictLabel = dictLabel
        e.dictValue = dictValue
        e.cssClass = cssClass
        e.listClass = listClass
        e.isDefault = isDefault
        e.status = status
        e.remark = remark
        e.dictTypeId = dictTypeId
        return e
    }
}

// 字典数据视图（回填 dictType 字符串）
class DictDataView(entity: DictDataEntity, val dictType: String?) {
    val dictCode = entity.dictCode
    val dictSort = entity.dictSort
    val dictLabel = entity.dictLabel
    val dictValue = entity.dictValue
    val cssClass = entity.cssClass
    val listClass = entity.listClass
    val isDefault = entity.isDefault
    val status = entity.status
    val remark = entity.remark
    val createTime: LocalDateTime? = entity.createTime
}
