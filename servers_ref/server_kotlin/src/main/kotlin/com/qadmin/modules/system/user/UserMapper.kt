package com.qadmin.modules.system.user

import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Mapper
import org.apache.ibatis.annotations.Param
import org.apache.ibatis.annotations.Select
import org.apache.ibatis.annotations.Update

// 用户 Mapper。BaseMapper 提供单表 CRUD（自动 del_flag 逻辑删除）；登录需带 password/salt 显式查询。
@Mapper
interface UserMapper : BaseMapper<UserEntity> {

    // 登录：按账号查（含密码/盐，仅未删除）
    @Select(
        "SELECT user_id, user_name, nick_name, password, salt, status, del_flag, tenant_id, dept_dept_id, allow_multi_session " +
            "FROM `sys_user` WHERE user_name = #{userName} AND del_flag = '0' LIMIT 1",
    )
    fun selectByUserName(@Param("userName") userName: String): UserEntity?

    // 改密自校验：按 id 查（含 password/salt，password/salt 实体标了 select=false 需显式查）
    @Select(
        "SELECT user_id, user_name, password, salt FROM `sys_user` WHERE user_id = #{userId} AND del_flag = '0' LIMIT 1",
    )
    fun selectWithPassword(@Param("userId") userId: Int): UserEntity?

    // 重置/改密：显式更新 password/salt（select=false 字段不便走 updateById），update_time 由代码设 UTC
    @Update(
        "UPDATE `sys_user` SET password = #{password}, salt = #{salt}, update_by = #{updateBy}, " +
            "update_time = UTC_TIMESTAMP() WHERE user_id = #{userId}",
    )
    fun updatePassword(
        @Param("userId") userId: Int,
        @Param("password") password: String,
        @Param("salt") salt: String,
        @Param("updateBy") updateBy: String,
    ): Int
}
