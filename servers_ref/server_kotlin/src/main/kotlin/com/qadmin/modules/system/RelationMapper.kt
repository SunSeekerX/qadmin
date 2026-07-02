package com.qadmin.modules.system

import org.apache.ibatis.annotations.Delete
import org.apache.ibatis.annotations.Insert
import org.apache.ibatis.annotations.Mapper
import org.apache.ibatis.annotations.Param
import org.apache.ibatis.annotations.Select

// 多对多关联表程序关联（无外键、无 ORM 关系）：sys_user_role / sys_user_post / sys_role_menu / sys_role_dept。
@Mapper
interface RelationMapper {

    // ===== 用户-角色 =====
    @Select("SELECT role_id FROM sys_user_role WHERE user_id = #{userId}")
    fun selectRoleIdsByUser(@Param("userId") userId: Int): List<Int>

    @Delete("DELETE FROM sys_user_role WHERE user_id = #{userId}")
    fun deleteUserRoles(@Param("userId") userId: Int): Int

    @Insert(
        "<script>INSERT INTO sys_user_role(user_id, role_id) VALUES " +
            "<foreach collection='roleIds' item='rid' separator=','>(#{userId}, #{rid})</foreach></script>",
    )
    fun insertUserRoles(@Param("userId") userId: Int, @Param("roleIds") roleIds: List<Int>): Int

    // ===== 用户-岗位 =====
    @Select("SELECT post_id FROM sys_user_post WHERE user_id = #{userId}")
    fun selectPostIdsByUser(@Param("userId") userId: Int): List<Int>

    @Delete("DELETE FROM sys_user_post WHERE user_id = #{userId}")
    fun deleteUserPosts(@Param("userId") userId: Int): Int

    @Insert(
        "<script>INSERT INTO sys_user_post(user_id, post_id) VALUES " +
            "<foreach collection='postIds' item='pid' separator=','>(#{userId}, #{pid})</foreach></script>",
    )
    fun insertUserPosts(@Param("userId") userId: Int, @Param("postIds") postIds: List<Int>): Int

    // ===== 角色-菜单 =====
    @Select("SELECT menu_id FROM sys_role_menu WHERE role_id = #{roleId}")
    fun selectMenuIdsByRole(@Param("roleId") roleId: Int): List<Int>

    @Delete("DELETE FROM sys_role_menu WHERE role_id = #{roleId}")
    fun deleteRoleMenus(@Param("roleId") roleId: Int): Int

    @Insert(
        "<script>INSERT INTO sys_role_menu(role_id, menu_id) VALUES " +
            "<foreach collection='menuIds' item='mid' separator=','>(#{roleId}, #{mid})</foreach></script>",
    )
    fun insertRoleMenus(@Param("roleId") roleId: Int, @Param("menuIds") menuIds: List<Int>): Int

    @Delete("DELETE FROM sys_role_menu WHERE menu_id = #{menuId}")
    fun deleteRoleMenusByMenu(@Param("menuId") menuId: Int): Int

    // ===== 角色-部门 =====
    @Select("SELECT dept_id FROM sys_role_dept WHERE role_id = #{roleId}")
    fun selectDeptIdsByRole(@Param("roleId") roleId: Int): List<Int>

    @Delete("DELETE FROM sys_role_dept WHERE role_id = #{roleId}")
    fun deleteRoleDepts(@Param("roleId") roleId: Int): Int

    @Insert(
        "<script>INSERT INTO sys_role_dept(role_id, dept_id) VALUES " +
            "<foreach collection='deptIds' item='did' separator=','>(#{roleId}, #{did})</foreach></script>",
    )
    fun insertRoleDepts(@Param("roleId") roleId: Int, @Param("deptIds") deptIds: List<Int>): Int

    // ===== authUser：角色的已/未分配用户 id =====
    @Select("SELECT user_id FROM sys_user_role WHERE role_id = #{roleId}")
    fun selectUserIdsByRole(@Param("roleId") roleId: Int): List<Int>

    @Delete(
        "<script>DELETE FROM sys_user_role WHERE role_id = #{roleId} AND user_id IN " +
            "<foreach collection='userIds' item='uid' open='(' separator=',' close=')'>#{uid}</foreach></script>",
    )
    fun deleteRoleUsers(@Param("roleId") roleId: Int, @Param("userIds") userIds: List<Int>): Int

    @Insert(
        "<script>INSERT INTO sys_user_role(user_id, role_id) VALUES " +
            "<foreach collection='userIds' item='uid' separator=','>(#{uid}, #{roleId})</foreach></script>",
    )
    fun insertRoleUsers(@Param("roleId") roleId: Int, @Param("userIds") userIds: List<Int>): Int
}
