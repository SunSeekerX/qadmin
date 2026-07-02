package com.qadmin.modules.system.user.mapper;

import java.util.List;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.user.entity.User;
import org.apache.ibatis.annotations.Delete;
import org.apache.ibatis.annotations.Insert;
import org.apache.ibatis.annotations.Mapper;
import org.apache.ibatis.annotations.Param;
import org.apache.ibatis.annotations.Select;

// 用户 Mapper：单表 CRUD 走 BaseMapper；关联中间表(sys_user_role/sys_user_post)用自定义 SQL 程序化查
@Mapper
public interface UserMapper extends BaseMapper<User> {

  // 查用户绑定的角色 id 列表（中间表 user_id/role_id 列）
  @Select("SELECT role_id FROM sys_user_role WHERE user_id = #{userId}")
  List<Integer> selectRoleIdsByUserId(@Param("userId") Integer userId);

  // 查这些角色下的所有用户 id（角色/数据权限变更后失效其登录态用，对齐 NestJS findUserIdsByRoleIds）
  @Select({
      "<script>",
      "SELECT DISTINCT user_id FROM sys_user_role WHERE role_id IN",
      "<foreach collection='roleIds' item='rid' open='(' separator=',' close=')'>#{rid}</foreach>",
      "</script>"})
  List<Integer> selectUserIdsByRoleIds(@Param("roleIds") List<Integer> roleIds);

  // 查用户绑定的岗位 id 列表
  @Select("SELECT post_id FROM sys_user_post WHERE user_id = #{userId}")
  List<Integer> selectPostIdsByUserId(@Param("userId") Integer userId);

  // 鉴权行：按主键查 tenant_id/status/del_flag，绕过 @TableLogic 软删过滤（读已删用户用）
  @Select("SELECT user_id userId, tenant_id tenantId, status, del_flag delFlag FROM sys_user WHERE user_id = #{userId}")
  java.util.Map<String, Object> selectAuthRow(@Param("userId") Integer userId);

  // 删除用户的角色绑定（重新分配前先清）
  @Delete("DELETE FROM sys_user_role WHERE user_id = #{userId}")
  int deleteUserRoles(@Param("userId") Integer userId);

  // 删除用户的岗位绑定
  @Delete("DELETE FROM sys_user_post WHERE user_id = #{userId}")
  int deleteUserPosts(@Param("userId") Integer userId);

  // 批量插入用户-角色绑定（单条多值 INSERT，防逐条循环）
  @Insert({
      "<script>",
      "INSERT IGNORE INTO sys_user_role(user_id, role_id) VALUES",
      "<foreach collection='roleIds' item='rid' separator=','>(#{userId}, #{rid})</foreach>",
      "</script>"})
  int insertUserRoles(@Param("userId") Integer userId, @Param("roleIds") List<Integer> roleIds);

  // 批量插入用户-岗位绑定
  @Insert({
      "<script>",
      "INSERT IGNORE INTO sys_user_post(user_id, post_id) VALUES",
      "<foreach collection='postIds' item='pid' separator=','>(#{userId}, #{pid})</foreach>",
      "</script>"})
  int insertUserPosts(@Param("userId") Integer userId, @Param("postIds") List<Integer> postIds);

  // 删除某角色下指定用户绑定（authUser/cancel）
  @Delete({
      "<script>",
      "DELETE FROM sys_user_role WHERE role_id = #{roleId} AND user_id IN",
      "<foreach collection='userIds' item='id' open='(' separator=',' close=')'>#{id}</foreach>",
      "</script>"})
  int deleteRoleUsers(@Param("roleId") Integer roleId, @Param("userIds") List<Integer> userIds);
}
