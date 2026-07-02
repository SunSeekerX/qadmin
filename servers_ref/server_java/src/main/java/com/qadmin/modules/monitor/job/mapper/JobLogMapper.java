package com.qadmin.modules.monitor.job.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.monitor.job.entity.JobLog;
import org.apache.ibatis.annotations.Mapper;

// 任务调度日志 Mapper：单表 CRUD 走 BaseMapper（物理删）
@Mapper
public interface JobLogMapper extends BaseMapper<JobLog> {
}
