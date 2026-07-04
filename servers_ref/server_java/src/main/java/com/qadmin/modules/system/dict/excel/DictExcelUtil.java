package com.qadmin.modules.system.dict.excel;

import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.alibaba.excel.EasyExcel;
import com.qadmin.common.ApiException;
import com.qadmin.modules.system.dict.entity.DictData;
import com.qadmin.modules.system.dict.entity.DictType;
import jakarta.servlet.http.HttpServletResponse;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

// 字典导出工具（对齐 NestJS excel.service + dict_type/dict_data 实体 @Excel）
// 显式组装列，规避 DictType/DictData 继承 BaseEntity 导致父类字段被 easyexcel 默认导出
// status 用 sys_normal_disable 字典翻译为中文标签（对齐 NestJS @Excel dictType: 'sys_normal_disable'）
public final class DictExcelUtil {

  private static final Logger log = LoggerFactory.getLogger(DictExcelUtil.class);

  private DictExcelUtil() {}

  // 字典类型导出列（对齐 NestJS DictType @Excel：字典编码/字典名称/字典类型/状态）
  private static final String[] TYPE_NAMES = {"字典编码", "字典名称", "字典类型", "状态"};

  // 字典数据导出列（对齐 NestJS DictData @Excel：isDefault 无 @Excel 不导出）
  private static final String[] DATA_NAMES = {"字典编码", "字典排序", "字典标签", "字典键值", "样式属性（其他样式扩展）", "表格回显样式", "状态"};

  // 导出字典类型列表为 xlsx，status 经字典翻译为中文标签
  public static void exportTypes(HttpServletResponse response, List<DictType> types, List<DictData> statusDict) {
    Map<String, String> statusLabel = buildStatusLabel(statusDict);
    List<List<Object>> rows = new ArrayList<>();
    for (DictType type : types) {
      List<Object> row = new ArrayList<>();
      row.add(type.getDictId());
      row.add(type.getDictName());
      row.add(type.getDictType());
      row.add(statusLabel.getOrDefault(type.getStatus(), ""));
      rows.add(row);
    }
    write(response, "dict_type", buildHead(TYPE_NAMES), rows);
  }

  // 导出字典数据列表为 xlsx，status 经字典翻译为中文标签
  public static void exportData(HttpServletResponse response, List<DictData> dataList, List<DictData> statusDict) {
    Map<String, String> statusLabel = buildStatusLabel(statusDict);
    List<List<Object>> rows = new ArrayList<>();
    for (DictData data : dataList) {
      List<Object> row = new ArrayList<>();
      row.add(data.getDictCode());
      row.add(data.getDictSort());
      row.add(data.getDictLabel());
      row.add(data.getDictValue());
      row.add(data.getCssClass());
      row.add(data.getListClass());
      row.add(statusLabel.getOrDefault(data.getStatus(), ""));
      rows.add(row);
    }
    write(response, "dict_data", buildHead(DATA_NAMES), rows);
  }

  // dictValue → dictLabel 映射（sys_normal_disable：0→正常 1→停用）
  private static Map<String, String> buildStatusLabel(List<DictData> statusDict) {
    Map<String, String> statusLabel = new LinkedHashMap<>();
    if (statusDict != null) {
      for (DictData d : statusDict) statusLabel.put(d.getDictValue(), d.getDictLabel());
    }
    return statusLabel;
  }

  // 单行表头转 easyexcel 的 List<List<String>>
  private static List<List<String>> buildHead(String[] names) {
    List<List<String>> head = new ArrayList<>();
    for (String name : names) head.add(Collections.singletonList(name));
    return head;
  }

  // 写 xlsx 到响应流（@Keep 端点自写响应，不走统一包装）
  private static void write(HttpServletResponse response, String fileName, List<List<String>> head, List<List<Object>> data) {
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
