package com.qadmin.modules.system.menu

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 菜单实体（树形，mpath 物化路径）。menuType: M目录 C菜单 F按钮。物理删除(无 del_flag)。
@TableName("sys_menu")
class MenuEntity : BaseEntity() {
    @TableId(value = "menu_id", type = IdType.AUTO)
    var menuId: Int? = null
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
    var mpath: String? = ""

    @TableField("parent_menu_id")
    var parentMenuId: Int? = null

    var isCache: String? = "0"
}
