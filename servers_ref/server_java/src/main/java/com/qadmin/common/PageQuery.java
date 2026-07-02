package com.qadmin.common;

// 分页查询基类（对齐 NestJS base_dto PaginationDto）。控制器用 @ModelAttribute 绑定查询参数
// 时间区间 params[beginTime]/params[endTime] 由控制器单独用 @RequestParam 绑定，不放这里
public class PageQuery {

  private Long pageNum = 1L;
  private Long pageSize = 10L;
  private String orderByColumn;
  private String isAsc;

  public Long getPageNum() { return pageNum; }
  public void setPageNum(Long v) { this.pageNum = v; }

  public Long getPageSize() { return pageSize; }
  public void setPageSize(Long v) { this.pageSize = v; }

  public String getOrderByColumn() { return orderByColumn; }
  public void setOrderByColumn(String v) { this.orderByColumn = v; }

  public String getIsAsc() { return isAsc; }
  public void setIsAsc(String v) { this.isAsc = v; }
}
