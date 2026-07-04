package com.qadmin.modules.system.config.excel;

import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.alibaba.excel.EasyExcel;
import com.qadmin.common.ApiException;
import com.qadmin.modules.system.config.entity.Config;
import com.qadmin.modules.system.dict.entity.DictData;
import jakarta.servlet.http.HttpServletResponse;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

// 参数配置导出工具（对齐 NestJS excel.service + SysConfig @Excel）
// config_type 用 sys_yes_no 字典翻译为中文标签（对齐 NestJS @Excel dictType: 'sys_yes_no'）
public final class ConfigExcelUtil {

  private static final Logger log = LoggerFactory.getLogger(ConfigExcelUtil.class);

  private ConfigExcelUtil() {}

  // 导出列（对齐 NestJS SysConfig @Excel：参数主键/参数名称/参数键名/参数键值/系统内置）
  private static final String[] NAMES = {"参数主键", "参数名称", "参数键名", "参数键值", "系统内置"};

  // 导出参数列表为 xlsx，config_type 经 sys_yes_no 字典翻译为中文标签
  public static void export(HttpServletResponse response, List<Config> configs, List<DictData> yesNoDict) {
    Map<String, String> typeLabel = buildLabel(yesNoDict);
    List<List<Object>> rows = new ArrayList<>();
    for (Config config : configs) {
      List<Object> row = new ArrayList<>();
      row.add(config.getConfigId());
      row.add(config.getConfigName());
      row.add(config.getConfigKey());
      row.add(config.getConfigValue());
      row.add(typeLabel.getOrDefault(config.getConfigType(), config.getConfigType()));
      rows.add(row);
    }
    write(response, "config", buildHead(NAMES), rows);
  }

  // dictValue → dictLabel 映射（sys_yes_no：Y→是 N→否）
  private static Map<String, String> buildLabel(List<DictData> dict) {
    Map<String, String> label = new LinkedHashMap<>();
    if (dict != null) {
      for (DictData d : dict) label.put(d.getDictValue(), d.getDictLabel());
    }
    return label;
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
