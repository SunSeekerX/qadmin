package com.qadmin.modules.monitor.job.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.monitor.job.entity.Job;
import org.apache.ibatis.annotations.Mapper;

// 定时任务 Mapper：单表 CRUD 走 BaseMapper（物理删）
@Mapper
public interface JobMapper extends BaseMapper<Job> {
}
