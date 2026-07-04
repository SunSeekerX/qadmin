package com.qadmin.modules.system.uipref;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper;
import com.fasterxml.jackson.core.type.TypeReference;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.modules.system.uipref.entity.SysUiPref;
import com.qadmin.modules.system.uipref.mapper.SysUiPrefMapper;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// 后台用户界面偏好服务（对齐 NestJS sys-ui-pref.service.ts）。分页 pageSize 按位置 key 记忆，登录用户存 DB
@Service
public class SysUiPrefService {

  private static final Logger log = LoggerFactory.getLogger(SysUiPrefService.class);
  private final SysUiPrefMapper uiPrefMapper;
  private final ObjectMapper mapper;

  public SysUiPrefService(SysUiPrefMapper uiPrefMapper, ObjectMapper mapper) {
    this.uiPrefMapper = uiPrefMapper;
    this.mapper = mapper;
  }

  // 解析 config 表里的分页挡位 JSON 数组（pagination_page_sizes_admin）。对齐 NestJS parsePageSizes
  // DB 配置值是系统边界：空/解析失败/格式非法返回 null，由前端用默认挡位兜底
  public List<Integer> parsePageSizes(String configValue) {
    if (configValue == null || configValue.isEmpty()) return null;
    try {
      List<Integer> parsed = mapper.readValue(configValue, new TypeReference<List<Integer>>() {});
      if (parsed == null || parsed.isEmpty()) return null;
      for (Integer item : parsed) {
        if (item == null || item <= 0) return null;
      }
      return parsed;
    } catch (Exception e) {
      // 配置值非法：打印堆栈后返回 null，前端兜底
      log.error("parse pageSizes failed configValue={}", configValue, e);
      return null;
    }
  }

  // 读取用户分页偏好映射 {位置key: pageSize}（对齐 getPagination，无记录返回空 map）
  public Map<String, Integer> getPagination(Integer userId) {
    SysUiPref row = findByUserId(userId);
    if (row == null || row.getPagination() == null || row.getPagination().isEmpty()) return new LinkedHashMap<>();
    try {
      return mapper.readValue(row.getPagination(), new TypeReference<Map<String, Integer>>() {});
    } catch (Exception e) {
      // DB JSON 列是系统边界：解析失败打印堆栈后返回空 map
      log.error("decode pagination failed userId={}", userId, e);
      return new LinkedHashMap<>();
    }
  }

  // 保存单个位置选择的 pageSize（读-改-写整张 JSON 映射；同一用户并发改偏好可忽略，对齐 setPagination）
  public void setPagination(Integer userId, String key, Integer size) {
    SysUiPref row = findByUserId(userId);
    if (row == null) {
      SysUiPref insert = new SysUiPref();
      insert.setUserId(userId);
      Map<String, Integer> init = new LinkedHashMap<>();
      init.put(key, size);
      insert.setPagination(toJson(init));
      // create_time/update_time/create_by/update_by/version 由 MetaObjectHandler 自动填充
      uiPrefMapper.insert(insert);
      return;
    }
    Map<String, Integer> map;
    try {
      String json = row.getPagination();
      map = (json == null || json.isEmpty()) ? new LinkedHashMap<>() : mapper.readValue(json, new TypeReference<Map<String, Integer>>() {});
    } catch (Exception e) {
      // 旧 JSON 损坏：打印堆栈后从空 map 重建
      log.error("decode pagination failed userId={}", userId, e);
      map = new LinkedHashMap<>();
    }
    map.put(key, size);
    // 按 id 更新 pagination + update_time，避开乐观锁对 version 的读取要求
    UpdateWrapper<SysUiPref> uw = new UpdateWrapper<>();
    uw.eq("id", row.getId())
        .set("pagination", toJson(map))
        .set("update_time", LocalDateTime.now(ZoneOffset.UTC));
    uiPrefMapper.update(null, uw);
  }

  // 按 user_id 查偏好行（user_id 唯一）
  private SysUiPref findByUserId(Integer userId) {
    QueryWrapper<SysUiPref> qw = new QueryWrapper<>();
    qw.eq("user_id", userId).last("LIMIT 1");
    return uiPrefMapper.selectOne(qw);
  }

  // map → JSON 字符串（内部数据，序列化失败时退回空对象串）
  private String toJson(Map<String, Integer> map) {
    try {
      return mapper.writeValueAsString(map);
    } catch (Exception e) {
      log.error("encode pagination failed", e);
      return "{}";
    }
  }
}
