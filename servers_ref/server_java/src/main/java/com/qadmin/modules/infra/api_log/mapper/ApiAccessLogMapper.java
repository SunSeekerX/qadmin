package com.qadmin.modules.infra.api_log.mapper;

import java.time.LocalDateTime;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.infra.api_log.entity.ApiAccessLog;
import org.apache.ibatis.annotations.Delete;
import org.apache.ibatis.annotations.Mapper;
import org.apache.ibatis.annotations.Param;

// API 访问日志 Mapper
@Mapper
public interface ApiAccessLogMapper extends BaseMapper<ApiAccessLog> {

  // 分批删除某时间点之前的访问日志（单批 1000 条，避免长锁），返回删除条数
  @Delete("DELETE FROM api_access_log WHERE create_time < #{cutoff} LIMIT 1000")
  int deleteBefore(@Param("cutoff") LocalDateTime cutoff);
}
