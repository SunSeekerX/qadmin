package com.qadmin.modules.system.uipref

import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Mapper
import org.apache.ibatis.annotations.Param
import org.apache.ibatis.annotations.Select

@Mapper
interface SysUiPrefMapper : BaseMapper<SysUiPrefEntity> {

    @Select("SELECT * FROM sys_ui_pref WHERE user_id = #{userId} LIMIT 1")
    fun selectByUserId(@Param("userId") userId: Int): SysUiPrefEntity?
}
