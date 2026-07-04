package com.qadmin.modules.system.user.excel;

import java.io.IOException;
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
import com.qadmin.modules.system.user.entity.User;
import jakarta.servlet.http.HttpServletResponse;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.web.multipart.MultipartFile;

// 用户导入导出工具（对齐 NestJS excel.service + server_go user_handler）
// 导出列：userId/userName/nickName/phonenumber/status（status 用 sys_normal_disable 字典翻译）
// 导入/模板列：userName/nickName/phonenumber/password/status，两行表头（第1行 propertyKey，第2行中文名）
public final class UserExcelUtil {

  private static final Logger log = LoggerFactory.getLogger(UserExcelUtil.class);

  private UserExcelUtil() {}

  // 导出列：propertyKey + 中文名（与 NestJS @Excel(EXPORT) 一致）
  private static final String[] EXPORT_KEYS = {"userId", "userName", "nickName", "phonenumber", "status"};
  private static final String[] EXPORT_NAMES = {"用户Id", "用户账号", "用户昵称", "手机号码", "帐号状态"};

  // 导入必填列：propertyKey + 中文名（与 NestJS @Excel(IMPORT) 一致），前 5 列严格校验顺序
  private static final String[] IMPORT_KEYS = {"userName", "nickName", "phonenumber", "password", "status"};
  private static final String[] IMPORT_NAMES = {"用户账号", "用户昵称", "手机号码", "密码", "帐号状态"};

  // 导入可选列（第 6 列起，按 propertyKey 行匹配；roleIds/postIds 单元格内逗号/分号分隔多值）
  private static final String[] OPTION_KEYS = {"deptId", "roleIds", "postIds"};
  private static final String[] OPTION_NAMES = {"部门ID", "角色ID(逗号分隔)", "岗位ID(逗号分隔)"};

  // 导出用户列表为 xlsx，status 经字典翻译为中文标签
  public static void export(HttpServletResponse response, List<User> users, List<DictData> statusDict) {
    // 字典值 → 标签映射
    Map<String, String> statusLabel = new LinkedHashMap<>();
    if (statusDict != null) {
      for (DictData d : statusDict) statusLabel.put(d.getDictValue(), d.getDictLabel());
    }
    List<List<Object>> rows = new ArrayList<>();
    for (User user : users) {
      List<Object> row = new ArrayList<>();
      row.add(user.getUserId());
      row.add(user.getUserName());
      row.add(user.getNickName());
      row.add(user.getPhonenumber());
      row.add(statusLabel.getOrDefault(user.getStatus(), ""));
      rows.add(row);
    }
    write(response, "user", buildHead(EXPORT_NAMES), rows);
  }

  // 下载导入模板：两行表头（propertyKey 行 + 中文名行），无数据行
  // 含必填 5 列 + 可选 deptId/roleIds/postIds 列
  public static void importTemplate(HttpServletResponse response) {
    // 第1行 propertyKey，第2行中文名（对齐 NestJS formatImport 的两行表头）
    List<String> keyRow = new ArrayList<>();
    Collections.addAll(keyRow, IMPORT_KEYS);
    Collections.addAll(keyRow, OPTION_KEYS);
    List<String> nameRow = new ArrayList<>();
    Collections.addAll(nameRow, IMPORT_NAMES);
    Collections.addAll(nameRow, OPTION_NAMES);
    List<List<String>> head = new ArrayList<>();
    head.add(keyRow);
    head.add(nameRow);
    write(response, "user_template", head, Collections.emptyList());
  }

  // 解析导入文件为 User 列表（第1行 propertyKey，第2行中文名，第3行起为数据）
  // 校验第1行 propertyKey 前 5 列与模板一致；可选列 deptId/roleIds/postIds 按 propertyKey 行定位列序
  public static List<User> parseImport(MultipartFile file) {
    List<Map<Integer, String>> raw;
    try {
      raw = EasyExcel.read(file.getInputStream()).sheet().headRowNumber(0).doReadSync();
    } catch (IOException e) {
      log.error("excel import parse failed", e);
      throw new ApiException("文件格式错误");
    }
    if (raw == null || raw.size() < 2) throw new ApiException("文件格式错误");
    // 校验首行必填 propertyKey
    Map<Integer, String> keyRow = raw.get(0);
    for (int i = 0; i < IMPORT_KEYS.length; i++) {
      String cell = keyRow.get(i);
      if (cell == null || !IMPORT_KEYS[i].equals(cell.trim())) throw new ApiException("文件格式错误");
    }
    // 定位可选列序（propertyKey → 列下标），缺失返回 -1
    int deptIdCol = colOf(keyRow, "deptId");
    int roleIdsCol = colOf(keyRow, "roleIds");
    int postIdsCol = colOf(keyRow, "postIds");
    List<User> result = new ArrayList<>();
    // 第3行起为数据（跳过 propertyKey 行 + 中文名行）
    for (int r = 2; r < raw.size(); r++) {
      Map<Integer, String> row = raw.get(r);
      String userName = cell(row, 0);
      String nickName = cell(row, 1);
      String phonenumber = cell(row, 2);
      String password = cell(row, 3);
      String status = cell(row, 4);
      // 整行为空跳过
      if (userName.isEmpty() && nickName.isEmpty() && phonenumber.isEmpty() && password.isEmpty() && status.isEmpty()) continue;
      User user = new User();
      user.setUserName(userName);
      user.setNickName(nickName);
      user.setPhonenumber(phonenumber);
      user.setPassword(password);
      user.setStatus(status);
      // 可选列：部门 id / 角色 id 列表 / 岗位 id 列表（逗号或分号分隔）
      if (deptIdCol >= 0) user.setDeptId(parseInt(cell(row, deptIdCol)));
      if (roleIdsCol >= 0) user.setRoleIds(parseIds(cell(row, roleIdsCol)));
      if (postIdsCol >= 0) user.setPostIds(parseIds(cell(row, postIdsCol)));
      result.add(user);
    }
    return result;
  }

  // propertyKey 行里某 key 的列下标，缺失返回 -1
  private static int colOf(Map<Integer, String> keyRow, String key) {
    for (Map.Entry<Integer, String> e : keyRow.entrySet()) {
      String v = e.getValue();
      if (v != null && key.equals(v.trim())) return e.getKey();
    }
    return -1;
  }

  // 单元格转 Integer，空/非法返回 null
  private static Integer parseInt(String s) {
    if (s == null || s.trim().isEmpty()) return null;
    try {
      return Integer.valueOf(s.trim());
    } catch (NumberFormatException e) {
      throw new ApiException("导入数据格式错误：" + s);
    }
  }

  // 单元格转 id 列表（逗号或分号分隔），空返回空列表
  private static List<Integer> parseIds(String s) {
    List<Integer> ids = new ArrayList<>();
    if (s == null || s.trim().isEmpty()) return ids;
    for (String part : s.split("[,;，；]")) {
      String t = part.trim();
      if (t.isEmpty()) continue;
      try {
        ids.add(Integer.valueOf(t));
      } catch (NumberFormatException e) {
        throw new ApiException("导入数据格式错误：" + s);
      }
    }
    return ids;
  }

  // 取单元格并 trim（缺失为空串）
  private static String cell(Map<Integer, String> row, int index) {
    String v = row.get(index);
    return v == null ? "" : v.trim();
  }

  // 单行表头转 easyexcel 的 List<List<String>>
  private static List<List<String>> buildHead(String[] names) {
    List<List<String>> head = new ArrayList<>();
    for (String name : names) head.add(Collections.singletonList(name));
    return head;
  }

  private static List<String> toList(String[] arr) {
    List<String> list = new ArrayList<>();
    Collections.addAll(list, arr);
    return list;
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
