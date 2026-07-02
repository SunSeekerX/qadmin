package com.qadmin.modules.system.role

import com.baomidou.mybatisplus.annotation.InterceptorIgnore
import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Mapper
import org.apache.ibatis.annotations.Param
import org.apache.ibatis.annotations.Select

// 角色 Mapper。程序关联 sys_user_role（无外键依赖）。
@Mapper
interface RoleMapper : BaseMapper<RoleEntity> {

    // 用户的角色列表（getInfo / 数据权限用）
    @Select(
        "SELECT r.* FROM sys_role r INNER JOIN sys_user_role ur ON ur.role_id = r.role_id " +
            "WHERE ur.user_id = #{userId} AND r.del_flag = '0'",
    )
    fun selectRolesByUserId(@Param("userId") userId: Int): List<RoleEntity>

    // 按租户查所有未删除角色（套餐菜单级联用）；@InterceptorIgnore 绕开租户行级过滤，由调用方传入显式 tenantId
    @InterceptorIgnore(tenantLine = "true")
    @Select("SELECT * FROM sys_role WHERE tenant_id = #{tenantId} AND del_flag = '0'")
    fun selectByTenantIdIgnoreLine(@Param("tenantId") tenantId: Int): List<RoleEntity>
}
