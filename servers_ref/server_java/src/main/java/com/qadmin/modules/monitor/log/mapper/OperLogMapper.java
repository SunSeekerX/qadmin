package com.qadmin.modules.monitor.log.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.monitor.log.entity.OperLog;
import org.apache.ibatis.annotations.Mapper;

// 操作日志 Mapper
@Mapper
public interface OperLogMapper extends BaseMapper<OperLog> {
}
