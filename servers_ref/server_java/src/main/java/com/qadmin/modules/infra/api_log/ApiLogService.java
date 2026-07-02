package com.qadmin.modules.infra.api_log;

import java.time.LocalDateTime;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.infra.api_log.dto.ApiLogDto;
import com.qadmin.modules.infra.api_log.entity.ApiAccessLog;
import com.qadmin.modules.infra.api_log.entity.ApiErrorLog;
import com.qadmin.modules.infra.api_log.mapper.ApiAccessLogMapper;
import com.qadmin.modules.infra.api_log.mapper.ApiErrorLogMapper;
import org.springframework.stereotype.Service;

// API 日志领域服务（对齐 NestJS api_log.service.ts）。写入由拦截器 fire-and-forget 调用，查删供 controller，分批清理供 cron
@Service
public class ApiLogService {

  private final ApiAccessLogMapper accessMapper;
  private final ApiErrorLogMapper errorMapper;

  public ApiLogService(ApiAccessLogMapper accessMapper, ApiErrorLogMapper errorMapper) {
    this.accessMapper = accessMapper;
    this.errorMapper = errorMapper;
  }

  // 写访问日志（热路径，调用方 fire-and-forget）
  public void addAccessLog(ApiAccessLog log) {
    accessMapper.insert(log);
  }

  // 写错误日志（热路径，调用方 fire-and-forget）
  public void addErrorLog(ApiErrorLog log) {
    errorMapper.insert(log);
  }

  // 访问日志分页（requestUrl 模糊、userId 精确、时间区间 +1 天，id 倒序）
  public PageTable accessList(ApiLogDto.ReqApiAccessLogList query) {
    QueryWrapper<ApiAccessLog> qw = new QueryWrapper<>();
    if (query.getRequestUrl() != null && !query.getRequestUrl().isEmpty()) qw.like("request_url", query.getRequestUrl());
    if (query.getUserId() != null) qw.eq("user_id", query.getUserId());
    // 时间区间按业务时区→UTC 转换（右闭、单边可用、DST 安全，对齐 NestJS bizDateRangeWhere）
    com.qadmin.common.BizDateRange.apply(qw, "create_time", query.getBeginTime(), query.getEndTime());
    qw.orderByDesc("id");
    Page<ApiAccessLog> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<ApiAccessLog> result = accessMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 错误日志分页（requestUrl 模糊、processStatus 精确，id 倒序）
  public PageTable errorList(ApiLogDto.ReqApiErrorLogList query) {
    QueryWrapper<ApiErrorLog> qw = new QueryWrapper<>();
    if (query.getRequestUrl() != null && !query.getRequestUrl().isEmpty()) qw.like("request_url", query.getRequestUrl());
    if (query.getProcessStatus() != null && !query.getProcessStatus().isEmpty()) qw.eq("process_status", query.getProcessStatus());
    qw.orderByDesc("id");
    Page<ApiErrorLog> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<ApiErrorLog> result = errorMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 更新错误日志处理状态（1已处理 2已忽略，对齐 updateErrorProcess）
  public void updateErrorProcess(Long id, String processStatus) {
    ApiErrorLog exist = errorMapper.selectById(id);
    if (exist == null) throw new ApiException("错误日志不存在");
    ApiErrorLog update = new ApiErrorLog();
    update.setId(id);
    update.setProcessStatus(processStatus);
    errorMapper.updateById(update);
  }

  // 清空访问日志（对齐 cleanAccess）
  public void cleanAccess() {
    accessMapper.delete(new QueryWrapper<>());
  }

  // 删除某时间点之前的访问日志，分批 LIMIT 1000 循环到无更多，返回删除条数
  public int cleanAccessBefore(LocalDateTime cutoff) {
    int total = 0;
    for (;;) {
      int affected = accessMapper.deleteBefore(cutoff);
      total += affected;
      if (affected < 1000) break;
    }
    return total;
  }

  // 删除某时间点之前的错误日志，分批 LIMIT 1000 循环到无更多，返回删除条数
  public int cleanErrorBefore(LocalDateTime cutoff) {
    int total = 0;
    for (;;) {
      int affected = errorMapper.deleteBefore(cutoff);
      total += affected;
      if (affected < 1000) break;
    }
    return total;
  }
}
