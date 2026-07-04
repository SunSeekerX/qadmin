package com.qadmin.modules.system.post.excel;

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
import com.qadmin.modules.system.post.entity.Post;
import jakarta.servlet.http.HttpServletResponse;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

// 岗位导出工具（对齐 NestJS excel.service + Post 实体 @Excel）
// 导出列：postId/postCode/postName/postSort/status（status 用 sys_normal_disable 字典翻译）
public final class PostExcelUtil {

  private static final Logger log = LoggerFactory.getLogger(PostExcelUtil.class);

  private PostExcelUtil() {}

  private static final String[] EXPORT_NAMES = {"岗位ID", "岗位编码", "岗位名称", "显示顺序", "状态"};

  // 导出岗位列表为 xlsx，status 经字典翻译为中文标签
  public static void export(HttpServletResponse response, List<Post> posts, List<DictData> statusDict) {
    Map<String, String> statusLabel = new LinkedHashMap<>();
    if (statusDict != null) {
      for (DictData d : statusDict) statusLabel.put(d.getDictValue(), d.getDictLabel());
    }
    List<List<Object>> rows = new ArrayList<>();
    for (Post post : posts) {
      List<Object> row = new ArrayList<>();
      row.add(post.getPostId());
      row.add(post.getPostCode());
      row.add(post.getPostName());
      row.add(post.getPostSort());
      row.add(statusLabel.getOrDefault(post.getStatus(), ""));
      rows.add(row);
    }
    write(response, "post", buildHead(EXPORT_NAMES), rows);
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
