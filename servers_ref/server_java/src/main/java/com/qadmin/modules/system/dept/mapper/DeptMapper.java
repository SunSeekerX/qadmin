package com.qadmin.modules.system.dept.mapper;

import java.util.List;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.dept.entity.Dept;
import org.apache.ibatis.annotations.Mapper;
import org.apache.ibatis.annotations.Param;
import org.apache.ibatis.annotations.Select;

// 部门 Mapper：单表 CRUD 走 BaseMapper；角色已勾选部门用自定义 SQL
@Mapper
public interface DeptMapper extends BaseMapper<Dept> {

  // 角色已勾选的部门 id 列表（roleDeptTreeselect 用）
  @Select({
      "SELECT d.dept_id FROM sys_dept d",
      "INNER JOIN sys_role_dept rd ON rd.dept_id = d.dept_id",
      "INNER JOIN sys_role r ON r.role_id = rd.role_id AND r.del_flag = '0'",
      "WHERE d.del_flag = '0' AND r.role_id = #{roleId}"})
  List<Integer> selectCheckedDeptIds(@Param("roleId") Integer roleId);
}
