package com.qadmin.modules.system.dept

import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Mapper
import org.apache.ibatis.annotations.Param
import org.apache.ibatis.annotations.Select

@Mapper
interface DeptMapper : BaseMapper<DeptEntity> {

    // 角色已勾选的部门 id（roleDeptTreeselect）
    @Select(
        "SELECT rd.dept_id FROM sys_role_dept rd INNER JOIN sys_dept d ON d.dept_id = rd.dept_id " +
            "WHERE rd.role_id = #{roleId} AND d.del_flag = '0'",
    )
    fun selectCheckedDeptIdsByRole(@Param("roleId") roleId: Int): List<Int>
}
