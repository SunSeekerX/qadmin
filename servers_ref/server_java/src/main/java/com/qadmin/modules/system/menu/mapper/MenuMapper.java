package com.qadmin.modules.system.menu.mapper;

import java.util.List;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.menu.entity.Menu;
import org.apache.ibatis.annotations.Delete;
import org.apache.ibatis.annotations.Mapper;
import org.apache.ibatis.annotations.Param;
import org.apache.ibatis.annotations.Select;
import org.apache.ibatis.annotations.Update;

// 菜单 Mapper：单表 CRUD 走 BaseMapper；路由树/权限标识/角色勾选用自定义 SQL（对齐 NestJS menu.service.ts）
@Mapper
public interface MenuMapper extends BaseMapper<Menu> {

  // 根据角色 id 列表查所有非空权限标识（join sys_role_menu + sys_role，role.status=0）
  @Select({
      "<script>",
      "SELECT DISTINCT m.perms FROM sys_menu m",
      "INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id",
      "INNER JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag = '0' AND r.status = '0'",
      "WHERE m.perms IS NOT NULL AND m.perms != ''",
      "AND r.role_id IN <foreach collection='roleIds' item='rid' open='(' separator=',' close=')'>#{rid}</foreach>",
      "</script>"})
  List<String> selectPermsByRoleIds(@Param("roleIds") List<Integer> roleIds);

  // admin：全部 C/M 菜单（排除 mpath 上挂着停用菜单 status=1 的节点），按 order_num 排序
  @Select({
      "SELECT m.menu_id menuId, m.create_time createTime, m.menu_name menuName, m.order_num orderNum,",
      "  m.status status, m.perms perms, m.icon icon, m.component component, m.menu_type menuType,",
      "  m.is_frame isFrame, m.is_cache isCache, m.visible visible, m.path path, m.query query,",
      "  IFNULL(m.parent_menu_id, 0) parentId",
      "FROM sys_menu m",
      "WHERE m.menu_type IN ('M','C')",
      "AND NOT EXISTS (SELECT m2.menu_id FROM sys_menu m2 WHERE m2.status = '1'",
      "  AND CONCAT('.', m.mpath) LIKE CONCAT('%.', m2.menu_id, '.%'))",
      "ORDER BY m.order_num"})
  List<Menu> selectRouterMenusForAdmin();

  // 普通角色：限定角色 id 列表的 C/M 菜单（同样排除停用祖先链）
  @Select({
      "<script>",
      "SELECT m.menu_id menuId, m.create_time createTime, m.menu_name menuName, m.order_num orderNum,",
      "  m.status status, m.perms perms, m.icon icon, m.component component, m.menu_type menuType,",
      "  m.is_frame isFrame, m.is_cache isCache, m.visible visible, m.path path, m.query query,",
      "  IFNULL(m.parent_menu_id, 0) parentId",
      "FROM sys_menu m",
      "INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id",
      "INNER JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag = '0' AND r.status = '0'",
      "WHERE m.menu_type IN ('M','C')",
      "AND r.role_id IN <foreach collection='roleIds' item='rid' open='(' separator=',' close=')'>#{rid}</foreach>",
      "AND NOT EXISTS (SELECT m2.menu_id FROM sys_menu m2 WHERE m2.status = '1'",
      "  AND CONCAT('.', m.mpath) LIKE CONCAT('%.', m2.menu_id, '.%'))",
      "GROUP BY m.menu_id ORDER BY m.order_num",
      "</script>"})
  List<Menu> selectRouterMenusForRoles(@Param("roleIds") List<Integer> roleIds);

  // 查持有该菜单(含子树)的角色下所有用户 id（菜单 perms/状态变更后失效其登录态用，对齐 NestJS findUserIdsByMenuId）
  @Select({
      "SELECT DISTINCT ur.user_id FROM sys_menu m",
      "INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id",
      "INNER JOIN sys_user_role ur ON ur.role_id = rm.role_id",
      "WHERE m.menu_id = #{menuId} OR CONCAT('.', m.mpath) LIKE CONCAT('%.', #{menuId}, '.%')"})
  List<Integer> selectUserIdsByMenuId(@Param("menuId") Integer menuId);

  // 角色已勾选菜单 id + menu_check_strictly 标记（roleMenuTreeselect 用）
  @Select({
      "SELECT m.menu_id menuId, m.mpath mpath, r.menu_check_strictly menuCheckStrictly",
      "FROM sys_menu m",
      "INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id",
      "INNER JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag = '0'",
      "WHERE r.role_id = #{roleId}"})
  List<java.util.Map<String, Object>> selectCheckedMenu(@Param("roleId") Integer roleId);

  // 删除菜单前解绑角色关联（对齐 NestJS delete 里 DELETE FROM sys_role_menu WHERE menu_id=?）
  @Delete("DELETE FROM sys_role_menu WHERE menu_id = #{menuId}")
  void deleteRoleMenuByMenuId(@Param("menuId") Integer menuId);

  // 改父级后级联刷新所有子孙的 mpath 前缀（对齐 NestJS UPDATE sys_menu SET mpath=REPLACE(...)）
  @Update("UPDATE sys_menu SET mpath = REPLACE(mpath, #{oldMpath}, #{newMpath}) WHERE mpath LIKE #{likeOld} AND menu_id != #{selfId}")
  void refreshDescendantMpath(@Param("oldMpath") String oldMpath, @Param("newMpath") String newMpath,
                              @Param("likeOld") String likeOld, @Param("selfId") Integer selfId);
}
