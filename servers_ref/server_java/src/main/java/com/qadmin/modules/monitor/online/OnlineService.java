package com.qadmin.modules.monitor.online;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.PageTable;
import com.qadmin.modules.monitor.online.dto.OnlineDto;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// 在线用户领域服务（对齐 NestJS online.service.ts）。从 qadmin:admin:online:* SCAN 读 session JSON
@Service
public class OnlineService {

  private static final Logger log = LoggerFactory.getLogger(OnlineService.class);
  // expireTime 格式对齐 loginTime：yyyy-MM-dd'T'HH:mm:ss（无毫秒无时区）
  private static final DateTimeFormatter EXPIRE_TIME_FMT = DateTimeFormatter.ofPattern("yyyy-MM-dd'T'HH:mm:ss");

  private final RedisService redis;
  private final ObjectMapper mapper;

  public OnlineService(RedisService redis, ObjectMapper mapper) {
    this.redis = redis;
    this.mapper = mapper;
  }

  // 查询在线用户：SCAN 全量 online key，逐个解析，按 ipaddr/userName 子串过滤
  public PageTable online(OnlineDto.ReqOnline query) {
    String ipaddr = query.getIpaddr() == null ? "" : query.getIpaddr();
    String userName = query.getUserName() == null ? "" : query.getUserName();

    List<OnlineDto.ResOnline> rows = new ArrayList<>();
    List<String> keys = redis.scan(SysRedisKeys.ADMIN_ONLINE_ALL_PATTERN, 100);
    for (String key : keys) {
      String val = redis.get(key);
      if (val == null) continue;
      try {
        OnlineDto.ResOnline row = mapper.readValue(val, OnlineDto.ResOnline.class);
        // userName 为空的脏数据跳过（对齐 NestJS data.userName 判定）
        if (row.getUserName() == null || row.getUserName().isEmpty()) continue;
        boolean ipMatch = row.getIpaddr() != null && row.getIpaddr().contains(ipaddr);
        boolean nameMatch = row.getUserName().contains(userName);
        if (ipMatch && nameMatch) {
          // 会话剩余有效期：跟随本端逐 key 取值风格再补一条 TTL（写入侧 TTL 与 JWT exp 同源）
          // TTL 负值两种：-1 无过期时间；-2 恰在 GET 与 TTL 之间过期，GET 既已拿到值，按 0 表达"即将失效"
          Long ttl = redis.getExpireSeconds(key);
          long expireSec = ttl == null ? -1L : ttl;
          row.setExpireSec(expireSec == -2L ? 0L : expireSec);
          // 格式对齐同记录的 loginTime（UTC 裸串，前端按 UTC 解析后转业务时区）
          row.setExpireTime(row.getExpireSec() >= 0
              ? LocalDateTime.now(ZoneOffset.UTC).plusSeconds(row.getExpireSec()).format(EXPIRE_TIME_FMT)
              : "");
          rows.add(row);
        }
      } catch (Exception e) {
        log.error("[online] 解析 session 失败 key={}", key, e);
      }
    }
    return new PageTable(rows, rows.size());
  }

  // 单条强退：只踢指定 session，不影响同用户其他会话（对齐 deletOnline）
  // tokenKey 形如 qadmin:admin:online:{uid}:{sid}
  public void forceLogout(String tokenKey) {
    String raw = redis.get(tokenKey);
    if (raw == null) return;
    try {
      Map<String, Object> data = mapper.readValue(raw, Map.class);
      Object jwtToken = data.get("jwtToken");
      if (jwtToken instanceof String jwt && !jwt.isEmpty()) {
        String rest = tokenKey.replace("qadmin:admin:online:", "");
        String userIdStr = rest.split(":")[0];
        int userId = Integer.parseInt(userIdStr);
        // 从单会话 token key 移除（仅匹配时）
        String singleToken = redis.get(SysRedisKeys.adminToken(userId));
        if (jwt.equals(singleToken)) redis.delete(SysRedisKeys.adminToken(userId));
        // 从多会话 Set 移除该条 token
        redis.sRem(SysRedisKeys.adminTokens(userId), jwt);
      }
    } catch (Exception e) {
      log.error("[online] 强退解析 session 失败 tokenKey={}", tokenKey, e);
    }
    // 只删这条 online key
    redis.delete(tokenKey);
  }
}
