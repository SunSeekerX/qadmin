package com.qadmin.common;

import java.util.List;

// 分页响应载体：序列化为 {rows,total}，经 FlatResponse 铺到根层 → {code,msg,rows,total}
// 对齐 NestJS 分页 service 返回的 {rows, total}（前端只读根层 response.rows / response.total）
public class PageTable {

  private final List<?> rows;
  private final long total;

  public PageTable(List<?> rows, long total) {
    this.rows = rows;
    this.total = total;
  }

  public List<?> getRows() { return rows; }

  public long getTotal() { return total; }
}
