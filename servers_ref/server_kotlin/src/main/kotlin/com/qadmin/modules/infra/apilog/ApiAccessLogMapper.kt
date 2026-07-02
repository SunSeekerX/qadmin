package com.qadmin.modules.infra.apilog

import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Mapper

@Mapper
interface ApiAccessLogMapper : BaseMapper<ApiAccessLogEntity>
