package com.qadmin.modules.monitor.log.excel;

import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.List;

import com.alibaba.excel.EasyExcel;
import com.qadmin.common.ApiException;
import jakarta.servlet.http.HttpServletResponse;

// xlsx 导出工具（easyexcel 写 HttpServletResponse）。@Keep 端点自己写响应流，不走统一包装
// 导出列由实体上的 @ExcelProperty/@ExcelIgnore 控制，导出原始值（不做字典翻译）
public final class ExcelExporter {

  private ExcelExporter() {}

  @SuppressWarnings("unchecked")
  public static <T> void write(HttpServletResponse response, String fileName, Class<T> clazz, List<?> rows) {
    try {
      response.setContentType("application/vnd.openxmlformats-officedocument.spreadsheetml.sheet");
      response.setCharacterEncoding("utf-8");
      String name = URLEncoder.encode(fileName, StandardCharsets.UTF_8).replace("+", "%20");
      response.setHeader("Content-Disposition", "attachment;filename*=utf-8''" + name + ".xlsx");
      EasyExcel.write(response.getOutputStream(), clazz).sheet("表格1").doWrite((List<T>) rows);
    } catch (Exception e) {
      throw new ApiException("导出失败：" + e.getMessage());
    }
  }
}
