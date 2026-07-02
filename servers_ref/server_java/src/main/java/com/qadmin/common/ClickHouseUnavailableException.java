package com.qadmin.common;

// ClickHouse(统计/分析)不可用：未就绪/查询失败/超时抛出（对齐 NestJS types.ts ClickHouseUnavailableException）
// 继承 RuntimeException（非 ApiException），由 GlobalExceptionHandler 映射为真实 HTTP 503 + body code=503，
// 让前端按状态码识别失败、不伪装成 HTTP 200/空/0。CH 弱依赖：缺失/连不上不阻塞启动、不报 500。
public class ClickHouseUnavailableException extends RuntimeException {

  public ClickHouseUnavailableException() {
    super("统计数据暂不可用，请稍后重试");
  }

  public ClickHouseUnavailableException(String msg) {
    super(msg);
  }
}
