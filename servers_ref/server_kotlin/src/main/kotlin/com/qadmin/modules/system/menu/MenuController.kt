package com.qadmin.modules.system.menu

import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Log
import com.qadmin.common.RepeatSubmit
import com.qadmin.common.RequiresPermissions
import com.qadmin.common.UserContext
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// 菜单管理控制器（端点对齐 server_go routes.go 124-135 / NestJS menu.controller.ts）。
// 前缀 /api-kotlin 由 WebConfig 自动加，此处写相对路径。
@RestController
@RequestMapping("/system/menu")
class MenuController(private val menuService: MenuService) {

    // 菜单列表（扁平，含 parentId）
    @GetMapping("/list")
    @RequiresPermissions(["system:menu:query"])
    fun list(
        @RequestParam(required = false) menuName: String?,
        @RequestParam(required = false) status: String?,
    ): Any? = DataObj.create(menuService.list(menuName, status))

    // 排除自身及子树（编辑上级菜单下拉用）
    @GetMapping("/list/exclude/{menuId}")
    @RequiresPermissions(["system:menu:query"])
    fun listExclude(@PathVariable menuId: Int): Any? = DataObj.create(menuService.listExclude(menuId))

    // 菜单树下拉（角色/租户管理分配菜单时也需要，允许多个权限之一）
    @GetMapping("/treeselect")
    @RequiresPermissions(["system:menu:query", "system:role:query", "system:tenant:add", "system:tenant:edit"])
    fun treeselect(): Any? = DataObj.create(menuService.treeselect())

    // 角色菜单树 + 已勾选 menuId（角色/菜单管理均可访问）
    @GetMapping("/roleMenuTreeselect/{roleId}")
    @RequiresPermissions(["system:role:query", "system:menu:query"])
    fun roleMenuTreeselect(@PathVariable roleId: Int): Any? = menuService.roleMenuTreeselect(roleId)

    // 菜单详情
    @GetMapping("/{menuId}")
    @RequiresPermissions(["system:menu:query"])
    fun getById(@PathVariable menuId: Int): Any? = DataObj.create(menuService.getById(menuId))

    // 新增菜单
    @PostMapping
    @RepeatSubmit
    @RequiresPermissions(["system:menu:add"])
    @Log(title = "菜单管理", businessType = BusinessType.INSERT)
    fun create(@RequestBody dto: MenuReqDto): Any? {
        val operator = UserContext.require().userName
        val menu = dto.toEntity().apply { createBy = operator; updateBy = operator }
        menuService.create(menu, dto.parentId)
        return com.qadmin.common.Ok.success()
    }

    // 修改菜单
    @PutMapping
    @RepeatSubmit
    @RequiresPermissions(["system:menu:edit"])
    @Log(title = "菜单管理", businessType = BusinessType.UPDATE)
    fun update(@RequestBody dto: MenuReqDto): Any? {
        val menu = dto.toEntity().apply { updateBy = UserContext.require().userName }
        menuService.update(menu, dto.parentId)
        return com.qadmin.common.Ok.success()
    }

    // 删除菜单
    @DeleteMapping("/{menuId}")
    @RequiresPermissions(["system:menu:remove"])
    @Log(title = "菜单管理", businessType = BusinessType.DELETE)
    fun delete(@PathVariable menuId: Int): Any? {
        menuService.delete(menuId)
        return com.qadmin.common.Ok.success()
    }
}

// 菜单新增/编辑请求体（前端字段，parentId→实体 parentMenuId 在 service 处理；mpath 由 service 维护，不接受前端传入）
class MenuReqDto {
    var menuId: Int? = null
    var parentId: Int? = null
    var menuName: String? = null
    var orderNum: Int? = 0
    var path: String? = ""
    var component: String? = null
    var query: String? = null
    var isFrame: Int? = 1
    var menuType: String? = ""
    var visible: String? = "0"
    var status: String? = "0"
    var perms: String? = null
    var icon: String? = "#"
    var isCache: String? = "0"
    var remark: String? = null

    // 映射为实体（parentMenuId 与 mpath 不在此设，交给 service 处理）
    fun toEntity(): MenuEntity {
        val e = MenuEntity()
        e.menuId = menuId
        e.menuName = menuName
        e.orderNum = orderNum
        e.path = path
        e.component = component
        e.query = query
        e.isFrame = isFrame
        e.menuType = menuType
        e.visible = visible
        e.status = status
        e.perms = perms
        e.icon = icon
        e.isCache = isCache
        e.remark = remark
        return e
    }
}
