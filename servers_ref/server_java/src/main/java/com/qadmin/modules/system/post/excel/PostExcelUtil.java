package com.qadmin.modules.system.post.excel;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.qadmin.common.ExcelResponseUtil;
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
    ExcelResponseUtil.write(response, "post", buildHead(EXPORT_NAMES), rows, log);
  }

  // 单行表头转 easyexcel 的 List<List<String>>
  private static List<List<String>> buildHead(String[] names) {
    List<List<String>> head = new ArrayList<>();
    for (String name : names) head.add(Collections.singletonList(name));
    return head;
  }
}
