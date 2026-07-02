package com.qadmin.modules.system.menu

import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Mapper
import org.apache.ibatis.annotations.Param
import org.apache.ibatis.annotations.Select

// 菜单 Mapper。权限标识与路由菜单的跨表查询（程序关联 sys_role_menu / sys_user_role）。
@Mapper
interface MenuMapper : BaseMapper<MenuEntity> {

    // 按角色 id 列表查权限标识（角色启用且未删，perms 非空）
    @Select(
        """<script>
        SELECT DISTINCT m.perms FROM sys_menu m
        INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
        INNER JOIN sys_role r ON r.role_id = rm.role_id
        WHERE r.status = '0' AND r.del_flag = '0' AND m.perms IS NOT NULL AND m.perms != ''
        AND rm.role_id IN <foreach collection='roleIds' item='id' open='(' separator=',' close=')'>#{id}</foreach>
        </script>""",
    )
    fun selectPermsByRoleIds(@Param("roleIds") roleIds: List<Int>): List<String>

    // 路由菜单(目录+菜单)：超管全量
    @Select("SELECT * FROM sys_menu WHERE menu_type IN ('M','C') AND status = '0' ORDER BY parent_menu_id ASC, order_num ASC")
    fun selectMenuTreeAll(): List<MenuEntity>

    // 路由菜单：按用户角色过滤
    @Select(
        """<script>
        SELECT DISTINCT m.* FROM sys_menu m
        INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
        INNER JOIN sys_user_role ur ON ur.role_id = rm.role_id
        WHERE ur.user_id = #{userId} AND m.menu_type IN ('M','C') AND m.status = '0'
        ORDER BY m.parent_menu_id ASC, m.order_num ASC
        </script>""",
    )
    fun selectMenuTreeByUser(@Param("userId") userId: Int): List<MenuEntity>
}
