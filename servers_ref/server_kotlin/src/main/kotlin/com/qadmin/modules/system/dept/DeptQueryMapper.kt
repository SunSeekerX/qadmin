package com.qadmin.modules.system.dept

import org.apache.ibatis.annotations.Mapper
import org.apache.ibatis.annotations.Param
import org.apache.ibatis.annotations.Select
import org.apache.ibatis.annotations.Update

// 部门原始投影/连表查询（DeptMapper 之外的补充，列名手写以输出前端要的 camelCase）。
@Mapper
interface DeptQueryMapper {

    // 部门列表（del_flag='0'，parentId = ifnull(parent_dept_id,0)，order_num/create_time 升序）
    @Select(
        "<script>SELECT dept_id AS deptId, dept_name AS deptName, order_num AS orderNum, status, " +
            "ifnull(parent_dept_id,0) AS parentId, create_time AS createTime FROM sys_dept WHERE del_flag = '0' " +
            "<if test='deptName != null and deptName != \"\"'> AND dept_name LIKE CONCAT('%',#{deptName},'%')</if>" +
            "<if test='status != null and status != \"\"'> AND status = #{status}</if>" +
            " ORDER BY order_num ASC, create_time ASC</script>",
    )
    fun selectDeptList(@Param("deptName") deptName: String?, @Param("status") status: String?): List<Map<String, Any?>>

    // 单部门详情（含 leader/phone/email）
    @Select(
        "SELECT dept_id AS deptId, dept_name AS deptName, order_num AS orderNum, status, leader, phone, email, " +
            "ifnull(parent_dept_id,0) AS parentId, create_time AS createTime FROM sys_dept " +
            "WHERE del_flag = '0' AND dept_id = #{deptId}",
    )
    fun selectDeptDetail(@Param("deptId") deptId: Int): Map<String, Any?>?

    // 排除自身及子树（mpath 物化路径）。对齐 NestJS outList / Go ListExclude。
    @Select(
        "SELECT dept_id AS deptId, dept_name AS deptName, order_num AS orderNum, status, " +
            "ifnull(parent_dept_id,0) AS parentId, create_time AS createTime FROM sys_dept " +
            "WHERE del_flag = '0' AND concat('.',mpath) NOT LIKE CONCAT('%.',#{deptId},'.%')",
    )
    fun selectDeptListExclude(@Param("deptId") deptId: Int): List<Map<String, Any?>>

    // 部门下拉树原始节点（带数据权限）：innerJoin user ON dept.create_by = user.user_name，
    // 拼入 DataScopeContext 的 SQL 片段（引用别名 dept/user）。对齐 NestJS treeselectByOrg / Go DeptTreeselectFiltered。
    @Select(
        "<script>SELECT dept.dept_id AS id, dept.dept_name AS label, ifnull(dept.parent_dept_id,0) AS parentId " +
            "FROM sys_dept dept INNER JOIN `sys_user` user ON dept.create_by = user.user_name " +
            "WHERE dept.del_flag = '0'" +
            "<if test='scopeSql != null and scopeSql != \"\"'> AND ${'$'}{scopeSql}</if>" +
            " GROUP BY dept.dept_id ORDER BY dept.parent_dept_id, dept.order_num</script>",
    )
    fun selectTreeNodesScoped(@Param("scopeSql") scopeSql: String?): List<Map<String, Any?>>

    // 部门下拉树原始节点（不带数据权限，roleDeptTreeselect 用）。对齐 NestJS treeselect。
    @Select(
        "SELECT dept_id AS id, dept_name AS label, ifnull(parent_dept_id,0) AS parentId FROM sys_dept " +
            "WHERE del_flag = '0' ORDER BY parent_dept_id, order_num",
    )
    fun selectTreeNodes(): List<Map<String, Any?>>

    // 该部门及其子部门下所有未删除用户 id（停用/删除部门时清缓存用）。对齐 Go clearDeptUserCache。
    @Select(
        "SELECT u.user_id FROM `sys_user` u INNER JOIN sys_dept d ON u.dept_dept_id = d.dept_id " +
            "WHERE u.del_flag = '0' AND concat('.',d.mpath) LIKE CONCAT('%.',#{deptId},'.%')",
    )
    fun selectUserIdsUnderDept(@Param("deptId") deptId: Int): List<Int>

    // 读取部门 mpath（编辑时取旧值）
    @Select("SELECT mpath FROM sys_dept WHERE dept_id = #{deptId}")
    fun selectMpath(@Param("deptId") deptId: Int): String?

    // 设置部门自身 mpath
    @Update("UPDATE sys_dept SET mpath = #{mpath} WHERE dept_id = #{deptId}")
    fun updateMpath(@Param("deptId") deptId: Int, @Param("mpath") mpath: String): Int

    // 级联更新子部门 mpath（旧前缀替换为新前缀）。对齐 Go AddOrUpdate 的 REPLACE 级联。
    @Update(
        "UPDATE sys_dept SET mpath = REPLACE(mpath, #{oldMpath}, #{newMpath}) " +
            "WHERE mpath LIKE CONCAT(#{oldMpath},'%') AND dept_id != #{deptId}",
    )
    fun cascadeUpdateChildMpath(
        @Param("deptId") deptId: Int,
        @Param("oldMpath") oldMpath: String,
        @Param("newMpath") newMpath: String,
    ): Int
}
