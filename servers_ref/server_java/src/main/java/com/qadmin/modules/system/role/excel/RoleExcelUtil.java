package com.qadmin.modules.system.role.excel;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.qadmin.common.ExcelResponseUtil;
import com.qadmin.modules.system.dict.entity.DictData;
import com.qadmin.modules.system.role.entity.Role;
import jakarta.servlet.http.HttpServletResponse;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

// 角色导出工具（对齐 NestJS role.entity @Excel + excel.service.export）
// 导出列：roleId/roleName/roleKey/roleSort/status（status 用 sys_normal_disable 字典翻译）
public final class RoleExcelUtil {

  private static final Logger log = LoggerFactory.getLogger(RoleExcelUtil.class);

  private RoleExcelUtil() {}

  // 导出列中文名（对齐 Role 实体 @Excel name）
  private static final String[] EXPORT_NAMES = {"角色ID", "角色名称", "角色权限字符串", "显示顺序", "角色状态"};

  // 导出角色列表为 xlsx，status 经字典翻译为中文标签
  public static void export(HttpServletResponse response, List<Role> roles, List<DictData> statusDict) {
    // 字典值 → 标签映射
    Map<String, String> statusLabel = new LinkedHashMap<>();
    if (statusDict != null) {
      for (DictData d : statusDict) statusLabel.put(d.getDictValue(), d.getDictLabel());
    }
    List<List<Object>> rows = new ArrayList<>();
    for (Role role : roles) {
      List<Object> row = new ArrayList<>();
      row.add(role.getRoleId());
      row.add(role.getRoleName());
      row.add(role.getRoleKey());
      row.add(role.getRoleSort());
      row.add(statusLabel.getOrDefault(role.getStatus(), ""));
      rows.add(row);
    }
    ExcelResponseUtil.write(response, "role", buildHead(EXPORT_NAMES), rows, log);
  }

  // 单行表头转 easyexcel 的 List<List<String>>
  private static List<List<String>> buildHead(String[] names) {
    List<List<String>> head = new ArrayList<>();
    for (String name : names) head.add(Collections.singletonList(name));
    return head;
  }
}
