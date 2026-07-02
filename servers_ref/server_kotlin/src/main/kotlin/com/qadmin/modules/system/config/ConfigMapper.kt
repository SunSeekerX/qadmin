package com.qadmin.modules.system.config

import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Mapper
import org.apache.ibatis.annotations.Param
import org.apache.ibatis.annotations.Select

@Mapper
interface ConfigMapper : BaseMapper<ConfigEntity> {

    @Select("SELECT * FROM sys_config WHERE config_key = #{configKey} LIMIT 1")
    fun selectByConfigKey(@Param("configKey") configKey: String): ConfigEntity?
}
