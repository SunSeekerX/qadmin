package com.qadmin.modules.system.role.mapper;

import java.util.List;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.role.entity.Role;
import org.apache.ibatis.annotations.Delete;
import org.apache.ibatis.annotations.Insert;
import org.apache.ibatis.annotations.Mapper;
import org.apache.ibatis.annotations.Param;
import org.apache.ibatis.annotations.Select;

// 角色 Mapper：关联中间表 sys_role_menu/sys_role_dept/sys_user_role 用自定义 SQL
@Mapper
public interface RoleMapper extends BaseMapper<Role> {

  // 查角色绑定的菜单 id 列表
  @Select("SELECT menu_id FROM sys_role_menu WHERE role_id = #{roleId}")
  List<Integer> selectMenuIdsByRoleId(@Param("roleId") Integer roleId);

  // 查角色绑定的部门 id 列表
  @Select("SELECT dept_id FROM sys_role_dept WHERE role_id = #{roleId}")
  List<Integer> selectDeptIdsByRoleId(@Param("roleId") Integer roleId);

  // 反查绑定该角色的用户 id 列表（已分配/未分配用户分页用）
  @Select("SELECT user_id FROM sys_user_role WHERE role_id = #{roleId}")
  List<Integer> selectUserIdsByRoleId(@Param("roleId") Integer roleId);

  // 清角色的菜单/部门绑定（重新分配前）
  @Delete("DELETE FROM sys_role_menu WHERE role_id = #{roleId}")
  int deleteRoleMenus(@Param("roleId") Integer roleId);

  @Delete("DELETE FROM sys_role_dept WHERE role_id = #{roleId}")
  int deleteRoleDepts(@Param("roleId") Integer roleId);

  // 批量插入角色-菜单绑定（防循环逐条 INSERT）
  @Insert({
      "<script>",
      "INSERT INTO sys_role_menu(role_id, menu_id) VALUES",
      "<foreach collection='menuIds' item='mid' separator=','>(#{roleId}, #{mid})</foreach>",
      "</script>"})
  int insertRoleMenus(@Param("roleId") Integer roleId, @Param("menuIds") List<Integer> menuIds);

  @Insert({
      "<script>",
      "INSERT INTO sys_role_dept(role_id, dept_id) VALUES",
      "<foreach collection='deptIds' item='did' separator=','>(#{roleId}, #{did})</foreach>",
      "</script>"})
  int insertRoleDepts(@Param("roleId") Integer roleId, @Param("deptIds") List<Integer> deptIds);

  // 批量插入用户-角色绑定（authUser/selectAll）
  @Insert({
      "<script>",
      "INSERT IGNORE INTO sys_user_role(user_id, role_id) VALUES",
      "<foreach collection='userIds' item='uid' separator=','>(#{uid}, #{roleId})</foreach>",
      "</script>"})
  int insertRoleUsers(@Param("roleId") Integer roleId, @Param("userIds") List<Integer> userIds);
}
