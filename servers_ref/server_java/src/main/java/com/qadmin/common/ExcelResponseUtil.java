package com.qadmin.common;

import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.List;

import com.alibaba.excel.EasyExcel;
import jakarta.servlet.http.HttpServletResponse;
import org.slf4j.Logger;

// 写 xlsx 到响应流（@Keep 端点自写响应，不走统一包装；保留各调用方的日志来源）
public final class ExcelResponseUtil {

  private ExcelResponseUtil() {}

  public static void write(
      HttpServletResponse response,
      String fileName,
      List<List<String>> head,
      List<List<Object>> data,
      Logger log) {
    try {
      response.setContentType("application/vnd.openxmlformats-officedocument.spreadsheetml.sheet");
      response.setCharacterEncoding("utf-8");
      String name = URLEncoder.encode(fileName, StandardCharsets.UTF_8).replace("+", "%20");
      response.setHeader("Content-Disposition", "attachment;filename*=utf-8''" + name + ".xlsx");
      EasyExcel.write(response.getOutputStream()).head(head).sheet("表格1").doWrite(data);
    } catch (Exception e) {
      // 导出失败打印完整堆栈
      log.error("excel export failed", e);
      throw new ApiException("导出失败：" + e.getMessage());
    }
  }
}
