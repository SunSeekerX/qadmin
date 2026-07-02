package com.qadmin.modules.system.tenant

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.fasterxml.jackson.annotation.JsonIgnore
import com.fasterxml.jackson.annotation.JsonProperty
import com.qadmin.common.BaseEntity
import com.qadmin.common.Json

// 租户套餐实体（对齐 NestJS TenantPackage）。套餐决定该租户管理员可分配的菜单权限。
// 软删 del_flag '0'/'2' 由 MP 全局逻辑删除处理。menuIds DB 为 json 列（String 承载），对外 JSON 序列化/反序列化为数组（对齐 NestJS）。
@TableName("sys_tenant_package")
class TenantPackageEntity : BaseEntity() {
    @TableId(value = "package_id", type = IdType.AUTO)
    var packageId: Int? = null
    var name: String? = null
    var status: String? = "0"

    // DB 列：JSON 数组字符串原样承载；@JsonIgnore 不直接出现在响应，改由下方 menuIdsArray 以 "menuIds" 名出/入
    @TableField("menu_ids")
    @JsonIgnore
    var menuIds: String? = "[]"

    var delFlag: String? = "0"

    // 对外 JSON 名 menuIds：读时把 DB 的 JSON 串解析成 Int 数组、写时把数组转回串（对齐 NestJS 数组契约）
    @get:JsonProperty("menuIds")
    var menuIdsArray: List<Int>
        get() = Json.parseIntArray(menuIds)
        set(value) { menuIds = Json.stringify(value) }
}
