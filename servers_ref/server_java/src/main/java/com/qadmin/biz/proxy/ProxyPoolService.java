package com.qadmin.biz.proxy;

import java.time.Instant;
import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.HashSet;
import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.biz.proxy.core.ProxyPoolCore;
import com.qadmin.biz.proxy.dto.ProxyDto;
import com.qadmin.biz.proxy.entity.ProxyConfig;
import com.qadmin.biz.proxy.entity.ProxyGroup;
import com.qadmin.biz.proxy.entity.ProxyGroupRel;
import com.qadmin.biz.proxy.entity.ProxyPool;
import com.qadmin.biz.proxy.mapper.ProxyConfigMapper;
import com.qadmin.biz.proxy.mapper.ProxyGroupMapper;
import com.qadmin.biz.proxy.mapper.ProxyGroupRelMapper;
import com.qadmin.biz.proxy.mapper.ProxyPoolMapper;
import com.qadmin.common.ApiException;
import com.qadmin.common.TimeUtil;
import com.qadmin.modules.system.i18n.BizErrors;
import com.qadmin.shared.DistributedLock;
import com.qadmin.shared.RedisService;
import jakarta.annotation.PreDestroy;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

// 代理池管理服务（对齐 NestJS proxy_pool.service.ts 管理面 + Go proxy_pool_service.go）
// 写路径：MySQL → 发布 config-changed 广播（运行态由各持有热路由的后端订阅重建；本端无热流量，只做管理面）
@Service
public class ProxyPoolService {

  private static final Logger log = LoggerFactory.getLogger(ProxyPoolService.class);

  private static final String HEALTH_CONFIG_KEY = "health_check";
  private static final String TRANSPORT_CONFIG_KEY = "transport";

  private final ProxyPoolMapper proxyMapper;
  private final ProxyGroupMapper groupMapper;
  private final ProxyGroupRelMapper relMapper;
  private final ProxyConfigMapper configMapper;
  private final RedisService redis;
  private final DistributedLock lock;
  private final ProxyStatsChService statsCh;
  private final ProxyTenant tenant;
  private final TlsFingerprintService tlsService;
  // 序列化 Redis configs/groups Hash 的 JSON 值（与 NestJS JSON.stringify 契约对齐）
  private final com.fasterxml.jackson.databind.ObjectMapper objectMapper;

  // ClickHouse 写入缓冲（对齐 NestJS requestLogRing / switchLogBuffer + 上限常量）
  // 容量上限到顶才丢（打 warn），CH 不可用时 flush 回填不丢；本端请求级数据来自 health_check/quality 探测
  private static final int REQUEST_LOG_RING_LIMIT = 50_000;
  private static final int SWITCH_LOG_BUFFER_LIMIT = 5_000;
  private final ConcurrentLinkedQueue<ProxyStatsChService.RequestLogEntry> requestLogRing = new ConcurrentLinkedQueue<>();
  private final AtomicInteger requestLogSize = new AtomicInteger(0);
  private final ConcurrentLinkedQueue<ProxyStatsChService.SwitchLogEntry> switchLogBuffer = new ConcurrentLinkedQueue<>();
  private final AtomicInteger switchLogSize = new AtomicInteger(0);
  // flush 重入保护（与 NestJS isFlushingCh 同义）
  private final AtomicBoolean flushingCh = new AtomicBoolean(false);

  public ProxyPoolService(ProxyPoolMapper proxyMapper, ProxyGroupMapper groupMapper,
                          ProxyGroupRelMapper relMapper, ProxyConfigMapper configMapper,
                          RedisService redis, DistributedLock lock, ProxyStatsChService statsCh,
                          com.fasterxml.jackson.databind.ObjectMapper objectMapper,
                          ProxyTenant tenant, TlsFingerprintService tlsService) {
    this.proxyMapper = proxyMapper;
    this.groupMapper = groupMapper;
    this.relMapper = relMapper;
    this.configMapper = configMapper;
    this.redis = redis;
    this.lock = lock;
    this.statsCh = statsCh;
    this.objectMapper = objectMapper;
    this.tenant = tenant;
    this.tlsService = tlsService;
  }

  private static LocalDateTime nowUtc() { return LocalDateTime.now(ZoneOffset.UTC); }

  // 配置变更广播：管理面写库后通知持热路由的后端重建（INCR 版本 + PUBLISH）
  private void publishConfigChanged() {
    try {
      redis.incr(ProxyPoolKeys.ROUTE_VERSION);
      redis.publish(ProxyPoolKeys.CONFIG_CHANGED_CHANNEL, "1");
    } catch (Exception e) {
      log.error("[proxy] 配置变更广播失败", e);
    }
  }

  // 构建 proxy 静态配置 JSON（与 NestJS buildStaticConfig + ProxyStaticConfig 契约逐字对齐），供持热路由后端 reloadFromRedis 读取
  private Map<String, Object> buildStaticConfig(ProxyPool p, List<Integer> groupIds) {
    Map<String, Object> config = new LinkedHashMap<>();
    config.put("id", p.getId());
    config.put("tenantId", p.getTenantId());
    config.put("name", p.getName());
    config.put("url", p.getUrl());
    config.put("status", p.getStatus());
    config.put("isHealthy", p.getIsHealthy() != null && p.getIsHealthy() == 1);
    config.put("baseWeight", p.getBaseWeight() == null ? 30 : p.getBaseWeight());
    config.put("tier", p.getTier() == null ? 3 : p.getTier());
    config.put("groupIds", groupIds);
    config.put("softConcurrencyLimit", p.getSoftConcurrencyLimit() == null ? 0 : p.getSoftConcurrencyLimit());
    config.put("hardConcurrencyLimit", p.getHardConcurrencyLimit() == null ? 0 : p.getHardConcurrencyLimit());
    if (p.getTransportConfig() != null) config.put("transportConfig", p.getTransportConfig());
    // expiresAtMs：UTC 墙钟 → epoch 毫秒（与 NestJS Date.getTime() 对齐）
    if (p.getExpiresAt() != null) config.put("expiresAtMs", p.getExpiresAt().toInstant(ZoneOffset.UTC).toEpochMilli());
    config.put("fallbackMode", p.getFallbackMode() == null ? "none" : p.getFallbackMode());
    if (p.getBackupProxyId() != null) config.put("backupProxyId", p.getBackupProxyId());
    config.put("expiryWarnDays", p.getExpiryWarnDays() == null ? 0 : p.getExpiryWarnDays());
    return config;
  }

  // 同步单个代理配置到 Redis configs Hash（对齐 NestJS syncSingleProxyToRedis）。失败打堆栈不阻塞写库
  private void syncProxyToRedis(Integer proxyId) {
    try {
      ProxyPool p = proxyMapper.selectById(proxyId);
      if (p == null) return;
      Map<String, Object> config = buildStaticConfig(p, getProxyGroupIds(proxyId));
      redis.hSet(ProxyPoolKeys.CONFIGS, String.valueOf(proxyId), objectMapper.writeValueAsString(config));
    } catch (Exception e) {
      log.error("[proxy] 同步代理配置到 Redis 失败 proxyId={}", proxyId, e);
    }
  }

  // 同步分组缓存到 Redis groups Hash（对齐 NestJS groupCache {id,name,status,transportConfig}）
  private void syncGroupToRedis(ProxyGroup g) {
    try {
      Map<String, Object> groupCache = new LinkedHashMap<>();
      groupCache.put("id", g.getId());
      groupCache.put("tenantId", g.getTenantId());
      groupCache.put("name", g.getName());
      groupCache.put("status", g.getStatus());
      if (g.getTransportConfig() != null) groupCache.put("transportConfig", g.getTransportConfig());
      redis.hSet(ProxyPoolKeys.GROUPS, String.valueOf(g.getId()), objectMapper.writeValueAsString(groupCache));
    } catch (Exception e) {
      log.error("[proxy] 同步分组配置到 Redis 失败 groupId={}", g.getId(), e);
    }
  }

  // ========== 初始化 ==========

  // 页面初始化数据（代理+分组+关联+健康检查配置+传输配置），对齐 getInitData
  public Map<String, Object> getInitData() {
    List<ProxyPool> proxies = proxyMapper.selectList(new QueryWrapper<ProxyPool>().orderByDesc("id"));
    List<ProxyGroup> groups = groupMapper.selectList(new QueryWrapper<ProxyGroup>().orderByAsc("sort").orderByAsc("id"));
    List<ProxyGroupRel> rels = relMapper.selectList(null);

    Map<Integer, List<Integer>> proxyGroups = new HashMap<>();
    for (ProxyGroupRel rel : rels) {
      proxyGroups.computeIfAbsent(rel.getProxyId(), k -> new ArrayList<>()).add(rel.getGroupId());
    }

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("proxies", Map.of("rows", proxies, "total", proxies.size()));
    result.put("groups", Map.of("rows", groups));
    result.put("proxyGroups", proxyGroups);
    result.put("healthCheckConfig", getHealthCheckConfig());
    result.put("transportConfig", getTransportConfig());
    return result;
  }

  // 路由表状态（调试）。本端无热路由表，返回最小调试信息（route 版本 + 代理计数）
  public Map<String, Object> getRouteStats() {
    String version = redis.get(ProxyPoolKeys.ROUTE_VERSION);
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("workerId", "java");
    result.put("version", version == null ? 0 : Long.parseLong(version));
    result.put("routeTableSize", 0);
    result.put("fallbackTableSize", 0);
    result.put("proxyStatesSize", 0);
    result.put("contextKeys", List.of());
    return result;
  }

  // ========== 代理 CRUD ==========

  // 列表查询（支持分页和筛选），对齐 findAll：无分页参数返回全量
  public Map<String, Object> findAll(String name, Integer status, Integer isHealthy, Integer groupId,
                                     Long pageNum, Long pageSize) {
    QueryWrapper<ProxyPool> qw = new QueryWrapper<>();
    if (groupId != null) {
      List<ProxyGroupRel> rels = relMapper.selectList(new QueryWrapper<ProxyGroupRel>().eq("group_id", groupId));
      List<Integer> ids = new ArrayList<>();
      for (ProxyGroupRel rel : rels) ids.add(rel.getProxyId());
      if (ids.isEmpty()) return Map.of("rows", List.of(), "total", 0);
      qw.in("id", ids);
    }
    if (name != null && !name.isEmpty()) qw.like("name", name);
    if (status != null) qw.eq("status", status);
    if (isHealthy != null) qw.eq("is_healthy", isHealthy);
    qw.orderByDesc("id");

    if (pageNum == null && pageSize == null) {
      List<ProxyPool> list = proxyMapper.selectList(qw);
      return Map.of("rows", list, "total", list.size());
    }
    Page<ProxyPool> page = new Page<>(pageNum == null ? 1 : pageNum, pageSize == null ? 10 : pageSize);
    IPage<ProxyPool> result = proxyMapper.selectPage(page, qw);
    return Map.of("rows", result.getRecords(), "total", result.getTotal());
  }

  public ProxyPool findById(Integer id) {
    ProxyPool proxy = proxyMapper.selectById(id);
    if (proxy == null) throw BizErrors.bizError("NOT_FOUND");
    return proxy;
  }

  public ProxyPool requireProxy(Integer id) {
    return findById(id);
  }

  private void requireProxies(List<Integer> ids) {
    if (ids == null || ids.isEmpty()) return;
    long count = proxyMapper.selectCount(new QueryWrapper<ProxyPool>().in("id", ids));
    if (count != ids.stream().distinct().count()) throw BizErrors.bizError("NOT_FOUND");
  }

  private void validateTransport(Map<String, Object> transport) {
    if (transport == null) return;
    Integer profileId = toInt(transport.get("tlsFingerprintProfileId"));
    if (profileId != null && profileId > 0) tlsService.findById(profileId);
  }

  // DTO 的 expiresAt 是业务时区时间字符串，转 UTC 存库（空串=清除到期），对齐 normalizeExpiryParams
  private void applyExpiryParams(ProxyPool p, String expiresAt, String fallbackMode, Integer backupProxyId, Integer expiryWarnDays) {
    if (backupProxyId != null && backupProxyId > 0) requireProxy(backupProxyId);
    if (expiresAt != null) {
      p.setExpiresAt(expiresAt.isEmpty() ? null : parseBizTime(expiresAt));
    }
    if (fallbackMode != null) p.setFallbackMode(fallbackMode);
    if (backupProxyId != null) p.setBackupProxyId(backupProxyId);
    if (expiryWarnDays != null) p.setExpiryWarnDays(expiryWarnDays);
  }

  // 业务时区时间字符串(YYYY-MM-DD HH:mm:ss) → UTC LocalDateTime
  private LocalDateTime parseBizTime(String s) {
    LocalDateTime local = LocalDateTime.parse(s.replace(" ", "T"));
    return local.atZone(TimeUtil.BIZ_ZONE).withZoneSameInstant(ZoneOffset.UTC).toLocalDateTime();
  }

  public ProxyPool create(ProxyDto.CreateProxy dto) {
    ProxyPool p = new ProxyPool();
    p.setTenantId(tenant.id());
    validateTransport(dto.getTransportConfig());
    p.setName(dto.getName());
    p.setUrl(dto.getUrl());
    if (dto.getRemark() != null) p.setRemark(dto.getRemark());
    if (dto.getBaseWeight() != null) p.setBaseWeight(dto.getBaseWeight());
    if (dto.getTier() != null) p.setTier(dto.getTier());
    p.setTransportConfig(ProxyPoolCore.sanitizeTransportConfig(dto.getTransportConfig()));
    applyExpiryParams(p, dto.getExpiresAt(), dto.getFallbackMode(), dto.getBackupProxyId(), dto.getExpiryWarnDays());
    proxyMapper.insert(p);
    syncProxyToRedis(p.getId());
    publishConfigChanged();
    return p;
  }

  // 批量创建：URL 校验 + 批量 INSERT（对齐 createMany）
  public Map<String, Object> createMany(List<ProxyDto.BatchCreateItem> items) {
    if (items == null || items.isEmpty()) {
      return Map.of("created", 0, "failed", 0, "createdIds", List.of(), "errors", List.of());
    }
    List<ProxyPool> valid = new ArrayList<>();
    List<Map<String, Object>> errors = new ArrayList<>();
    for (int i = 0; i < items.size(); i++) {
      ProxyDto.BatchCreateItem item = items.get(i);
      String url = item.getUrl() == null ? "" : item.getUrl().trim();
      if (url.isEmpty()) {
        errors.add(Map.of("index", i, "url", item.getUrl() == null ? "" : item.getUrl(), "reason", "URL 为空"));
        continue;
      }
      if (!ProxyPoolCore.isValidProxyUrl(url)) {
        errors.add(Map.of("index", i, "url", url, "reason", "URL 格式错误，需要 protocol://host:port"));
        continue;
      }
      ProxyPool p = new ProxyPool();
      p.setTenantId(tenant.id());
      p.setName(item.getName());
      p.setUrl(url);
      valid.add(p);
    }
    if (valid.isEmpty()) {
      return Map.of("created", 0, "failed", errors.size(), "createdIds", List.of(), "errors", errors);
    }
    List<Integer> createdIds = new ArrayList<>();
    for (ProxyPool p : valid) {
      proxyMapper.insert(p);
      createdIds.add(p.getId());
    }
    for (Integer createdId : createdIds) syncProxyToRedis(createdId);
    publishConfigChanged();
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("created", valid.size());
    result.put("failed", errors.size());
    result.put("createdIds", createdIds);
    result.put("errors", errors);
    return result;
  }

  // 更新代理（前端传 camelCase 任意字段子集，合并非空字段）
  public void update(Integer id, Map<String, Object> body) {
    ProxyPool p = proxyMapper.selectById(id);
    if (p == null) throw new ApiException("代理 " + id + " 不存在");
    if (body.containsKey("name")) p.setName((String) body.get("name"));
    if (body.containsKey("url")) p.setUrl((String) body.get("url"));
    if (body.containsKey("status")) p.setStatus(toInt(body.get("status")));
    if (body.containsKey("remark")) p.setRemark((String) body.get("remark"));
    if (body.containsKey("baseWeight")) p.setBaseWeight(toInt(body.get("baseWeight")));
    if (body.containsKey("tier")) p.setTier(toInt(body.get("tier")));
    if (body.containsKey("transportConfig")) {
      @SuppressWarnings("unchecked")
      Map<String, Object> tc = (Map<String, Object>) body.get("transportConfig");
      validateTransport(tc);
      p.setTransportConfig(ProxyPoolCore.sanitizeTransportConfig(tc));
    }
    applyExpiryParams(p,
        body.containsKey("expiresAt") ? String.valueOf(body.get("expiresAt") == null ? "" : body.get("expiresAt")) : null,
        body.containsKey("fallbackMode") ? (String) body.get("fallbackMode") : null,
        body.containsKey("backupProxyId") ? toInt(body.get("backupProxyId")) : null,
        body.containsKey("expiryWarnDays") ? toInt(body.get("expiryWarnDays")) : null);
    proxyMapper.updateById(p);
    syncProxyToRedis(id);
    publishConfigChanged();
  }

  @Transactional
  public void delete(Integer id) {
    // 删库前先取分组归属，删后从 Redis configs Hash + 各分组成员集移除（对齐 NestJS 数据面清理）
    List<Integer> groupIds = getProxyGroupIds(id);
    relMapper.delete(new QueryWrapper<ProxyGroupRel>().eq("proxy_id", id));
    proxyMapper.deleteById(id);
    redis.hDel(ProxyPoolKeys.CONFIGS, String.valueOf(id));
    for (Integer gid : groupIds) redis.sRem(ProxyPoolKeys.groupMembers(gid), String.valueOf(id));
    publishConfigChanged();
  }

  @Transactional
  public void deleteMany(List<Integer> ids) {
    if (ids == null || ids.isEmpty()) return;
    // 删库前先取各代理分组归属，删后逐一从 Redis configs Hash + 分组成员集移除
    Map<Integer, List<Integer>> proxyGroups = getProxiesGroupIds(ids);
    relMapper.delete(new QueryWrapper<ProxyGroupRel>().in("proxy_id", ids));
    proxyMapper.deleteByIds(ids);
    for (Integer id : ids) {
      redis.hDel(ProxyPoolKeys.CONFIGS, String.valueOf(id));
      for (Integer gid : proxyGroups.getOrDefault(id, List.of())) redis.sRem(ProxyPoolKeys.groupMembers(gid), String.valueOf(id));
    }
    publishConfigChanged();
  }

  // 健康检查回写：连续失败 +1，>=3 次且原健康则置不健康；健康则清零（对齐 onHealthChanged）
  public void onHealthChanged(Integer proxyId, boolean healthy) {
    ProxyPool p = proxyMapper.selectById(proxyId);
    if (p == null) return;
    boolean wasHealthy = p.getIsHealthy() != null && p.getIsHealthy() == 1;
    if (healthy) {
      p.setIsHealthy(1);
      p.setHealthCheckFailures(0);
      p.setLastHealthCheck(nowUtc());
      proxyMapper.updateById(p);
      // isHealthy 变更影响选路，同步 Redis 配置并广播
      if (!wasHealthy) { syncProxyToRedis(proxyId); publishConfigChanged(); }
      return;
    }
    int failures = (p.getHealthCheckFailures() == null ? 0 : p.getHealthCheckFailures()) + 1;
    p.setHealthCheckFailures(failures);
    p.setLastHealthCheck(nowUtc());
    if (failures >= 3 && wasHealthy) p.setIsHealthy(0);
    proxyMapper.updateById(p);
    if (failures >= 3 && wasHealthy) { syncProxyToRedis(proxyId); publishConfigChanged(); }
  }

  // ========== 分组管理 ==========

  public List<ProxyGroup> findAllGroups() {
    return groupMapper.selectList(new QueryWrapper<ProxyGroup>().orderByAsc("sort").orderByAsc("id"));
  }

  public ProxyGroup createGroup(ProxyDto.CreateProxyGroup dto) {
    ProxyGroup g = new ProxyGroup();
    g.setTenantId(tenant.id());
    validateTransport(dto.getTransportConfig());
    g.setName(dto.getName());
    g.setDescription(dto.getDescription());
    if (dto.getStatus() != null) g.setStatus(dto.getStatus());
    if (dto.getSort() != null) g.setSort(dto.getSort());
    g.setTransportConfig(ProxyPoolCore.sanitizeTransportConfig(dto.getTransportConfig()));
    groupMapper.insert(g);
    syncGroupToRedis(g);
    publishConfigChanged();
    return g;
  }

  public void updateGroup(Integer id, Map<String, Object> body) {
    ProxyGroup g = groupMapper.selectById(id);
    if (g == null) throw new ApiException("分组 " + id + " 不存在");
    if (body.containsKey("name")) g.setName((String) body.get("name"));
    if (body.containsKey("description")) g.setDescription((String) body.get("description"));
    if (body.containsKey("status")) g.setStatus(toInt(body.get("status")));
    if (body.containsKey("sort")) g.setSort(toInt(body.get("sort")));
    if (body.containsKey("transportConfig")) {
      @SuppressWarnings("unchecked")
      Map<String, Object> tc = (Map<String, Object>) body.get("transportConfig");
      validateTransport(tc);
      g.setTransportConfig(ProxyPoolCore.sanitizeTransportConfig(tc));
    }
    groupMapper.updateById(g);
    syncGroupToRedis(g);
    publishConfigChanged();
  }

  // 删除分组（分组写锁内：删关联 + 删分组），对齐 deleteGroup 的 withGroupWriteLock
  public void deleteGroup(Integer id) {
    if (groupMapper.selectById(id) == null) throw BizErrors.bizError("NOT_FOUND");
    boolean ran = lock.withLock(ProxyPoolKeys.GROUP_WRITE_LOCK, ProxyPoolKeys.GROUP_WRITE_LOCK_MS, () -> {
      // 删前先取受影响代理（属于该分组的），删后重写其 Redis configs 的 groupIds 去掉本分组（对齐 NestJS deleteGroup）
      List<ProxyGroupRel> affectedRels = relMapper.selectList(new QueryWrapper<ProxyGroupRel>().eq("group_id", id));
      List<Integer> affectedProxyIds = new ArrayList<>();
      for (ProxyGroupRel rel : affectedRels) affectedProxyIds.add(rel.getProxyId());
      relMapper.delete(new QueryWrapper<ProxyGroupRel>().eq("group_id", id));
      groupMapper.deleteById(id);
      redis.hDel(ProxyPoolKeys.GROUPS, String.valueOf(id));
      redis.delete(ProxyPoolKeys.groupMembers(id));
      // rel 已删，getProxyGroupIds 返回的就是去掉本分组后的新归属，重写每个受影响代理的 configs 静态配置
      for (Integer proxyId : affectedProxyIds) syncProxyToRedis(proxyId);
      publishConfigChanged();
    });
    if (!ran) throw new ApiException("分组操作正在进行中，请稍后重试");
  }

  // ========== 代理-分组关联 ==========

  public List<Integer> getProxyGroupIds(Integer proxyId) {
    requireProxy(proxyId);
    List<ProxyGroupRel> rels = relMapper.selectList(new QueryWrapper<ProxyGroupRel>().eq("proxy_id", proxyId));
    List<Integer> ids = new ArrayList<>();
    for (ProxyGroupRel rel : rels) ids.add(rel.getGroupId());
    return ids;
  }

  public Map<Integer, List<Integer>> getProxiesGroupIds(List<Integer> proxyIds) {
    Map<Integer, List<Integer>> result = new HashMap<>();
    if (proxyIds == null || proxyIds.isEmpty()) return result;
    requireProxies(proxyIds);
    List<ProxyGroupRel> rels = relMapper.selectList(new QueryWrapper<ProxyGroupRel>().in("proxy_id", proxyIds));
    for (ProxyGroupRel rel : rels) {
      result.computeIfAbsent(rel.getProxyId(), k -> new ArrayList<>()).add(rel.getGroupId());
    }
    return result;
  }

  // 设置代理分组（分组写锁内：校验代理/目标分组存在 → 先删再加，去重），对齐 setProxyGroups
  public void setProxyGroups(Integer proxyId, List<Integer> groupIds) {
    boolean ran = lock.withLock(ProxyPoolKeys.GROUP_WRITE_LOCK, ProxyPoolKeys.GROUP_WRITE_LOCK_MS, () -> {
      if (proxyMapper.selectById(proxyId) == null) throw new ApiException("代理 " + proxyId + " 不存在");
      List<Integer> unique = new ArrayList<>();
      if (groupIds != null) {
        for (Integer gid : groupIds) if (!unique.contains(gid)) unique.add(gid);
      }
      if (!unique.isEmpty()) {
        List<ProxyGroup> existing = groupMapper.selectList(new QueryWrapper<ProxyGroup>().in("id", unique).select("id"));
        List<Integer> existingIds = new ArrayList<>();
        for (ProxyGroup g : existing) existingIds.add(g.getId());
        List<Integer> invalid = new ArrayList<>();
        for (Integer gid : unique) if (!existingIds.contains(gid)) invalid.add(gid);
        if (!invalid.isEmpty()) throw new ApiException("分组 " + invalid + " 不存在");
      }
      // 旧分组归属（用于从 Redis 成员集移除）
      List<Integer> oldGroupIds = getProxyGroupIds(proxyId);
      relMapper.delete(new QueryWrapper<ProxyGroupRel>().eq("proxy_id", proxyId));
      for (Integer gid : unique) {
        ProxyGroupRel rel = new ProxyGroupRel();
        rel.setTenantId(tenant.id());
        rel.setProxyId(proxyId);
        rel.setGroupId(gid);
        relMapper.insert(rel);
      }
      // 同步 Redis：移出不再归属的分组成员集、加入新分组成员集，并更新代理配置的 groupIds（对齐 NestJS setProxyGroups）
      for (Integer gid : oldGroupIds) if (!unique.contains(gid)) redis.sRem(ProxyPoolKeys.groupMembers(gid), String.valueOf(proxyId));
      for (Integer gid : unique) if (!oldGroupIds.contains(gid)) redis.sAdd(ProxyPoolKeys.groupMembers(gid), String.valueOf(proxyId));
      syncProxyToRedis(proxyId);
      publishConfigChanged();
    });
    if (!ran) throw new ApiException("分组操作正在进行中，请稍后重试");
  }

  // ========== 健康检查配置（partial merge）==========

  private QueryWrapper<ProxyConfig> configQuery(String key) {
    return new QueryWrapper<ProxyConfig>().eq("config_key", key).eq("tenant_id", tenant.id());
  }

  public Set<Integer> disabledHealthTenants() {
    Set<Integer> disabled = new HashSet<>();
    for (ProxyConfig config : configMapper.selectList(new QueryWrapper<ProxyConfig>().eq("config_key", HEALTH_CONFIG_KEY))) {
      if (config.getConfigJson() != null && Boolean.FALSE.equals(config.getConfigJson().get("cronEnabled"))) disabled.add(config.getTenantId());
    }
    return disabled;
  }

  public Map<String, Object> getHealthCheckConfig() {
    ProxyConfig cfg = configMapper.selectOne(configQuery(HEALTH_CONFIG_KEY));
    boolean cronEnabled = true;
    if (cfg != null && cfg.getConfigJson() != null) {
      Object v = cfg.getConfigJson().get("cronEnabled");
      if (v instanceof Boolean b) cronEnabled = b;
    }
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("cronEnabled", cronEnabled);
    return result;
  }

  public Map<String, Object> updateHealthCheckConfig(ProxyDto.UpdateHealthCheckConfig dto) {
    Map<String, Object> current = getHealthCheckConfig();
    if (dto.getCronEnabled() != null) current.put("cronEnabled", dto.getCronEnabled());
    ProxyConfig cfg = configMapper.selectOne(configQuery(HEALTH_CONFIG_KEY));
    Map<String, Object> jsonVal = new LinkedHashMap<>();
    jsonVal.put("cronEnabled", current.get("cronEnabled"));
    if (cfg == null) {
      cfg = new ProxyConfig();
      cfg.setTenantId(tenant.id());
      cfg.setConfigKey(HEALTH_CONFIG_KEY);
      cfg.setConfigValue("");
      cfg.setDescription("健康检查配置");
      cfg.setConfigJson(jsonVal);
      configMapper.insert(cfg);
    } else {
      cfg.setConfigJson(jsonVal);
      configMapper.updateById(cfg);
    }
    publishConfigChanged();
    log.info("[proxy] 健康检查配置已更新: cronEnabled={}", current.get("cronEnabled"));
    return current;
  }

  // ========== 传输层配置（全局默认，存 biz_proxy_config config_key=transport）==========

  public Map<String, Object> getTransportConfig() {
    ProxyConfig cfg = configMapper.selectOne(configQuery(TRANSPORT_CONFIG_KEY));
    if (cfg == null || cfg.getConfigJson() == null) return new LinkedHashMap<>();
    return cfg.getConfigJson();
  }

  public Map<String, Object> updateTransportConfig(Map<String, Object> body) {
    validateTransport(body);
    Map<String, Object> merged = new LinkedHashMap<>(getTransportConfig());
    for (Map.Entry<String, Object> e : body.entrySet()) {
      if (e.getValue() != null) merged.put(e.getKey(), e.getValue());
    }
    ProxyConfig cfg = configMapper.selectOne(configQuery(TRANSPORT_CONFIG_KEY));
    if (cfg == null) {
      cfg = new ProxyConfig();
      cfg.setTenantId(tenant.id());
      cfg.setConfigKey(TRANSPORT_CONFIG_KEY);
      cfg.setConfigValue("");
      cfg.setDescription("传输层配置");
      cfg.setConfigJson(merged);
      configMapper.insert(cfg);
    } else {
      cfg.setConfigJson(merged);
      configMapper.updateById(cfg);
    }
    publishConfigChanged();
    return merged;
  }

  // ========== per-context 运行态统计 ==========
  // 本端无热路由表，运行态统计为空（与持热路由的后端共库不冲突）；前端 { workerId, stats } 形态兼容
  public Map<String, Object> getProxyContextStats(Integer proxyId) {
    requireProxy(proxyId);
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("workerId", "java");
    result.put("stats", List.of());
    return result;
  }

  // ========== ClickHouse 写入缓冲（对齐 NestJS recordResult ring push / recordProxySwitch / flush / drain）==========

  // 记录单次请求结果到 ring buffer（健康探测/质量检测产生），到上限丢弃不阻塞主流程
  // ok=1 时 errorType 写 'ok'（与 NestJS 一致），失败时传入分类错误码
  public void recordRequestLog(int proxyId, String contextKey, boolean ok, long latencyMs, String errorType) {
    if (requestLogSize.get() >= REQUEST_LOG_RING_LIMIT) return;
    String et = ok ? "ok" : (errorType == null || errorType.isEmpty() ? "other" : errorType);
    requestLogRing.add(new ProxyStatsChService.RequestLogEntry(
        System.currentTimeMillis(), tenant.id(), proxyId, contextKey, ok ? 1 : 0, latencyMs, et));
    requestLogSize.incrementAndGet();
  }

  // 记录代理切换事件（对外 API，供数据面调用；本端暂无数据面调用者，留 API + buffer 对齐 NestJS）
  // eventTime 由本方法补当前 UTC ISO 时刻，对齐 NestJS recordProxySwitch
  public void recordProxySwitch(int proxyIdFrom, int proxyIdTo, String contextKey, String switchSource,
                                int channelId, int channelKeyId, String reason, String detail) {
    if (switchLogSize.get() >= SWITCH_LOG_BUFFER_LIMIT) return;
    ProxyStatsChService.SwitchLogEntry e = new ProxyStatsChService.SwitchLogEntry();
    e.tenantId = tenant.id();
    e.eventTime = Instant.now().toString();
    e.proxyIdFrom = proxyIdFrom;
    e.proxyIdTo = proxyIdTo;
    e.contextKey = contextKey;
    e.switchSource = switchSource;
    e.channelId = channelId;
    e.channelKeyId = channelKeyId;
    e.reason = reason;
    e.detail = detail == null ? "" : detail;
    switchLogBuffer.add(e);
    switchLogSize.incrementAndGet();
  }

  // 定时 flush 两 buffer 到 ClickHouse（每 10s，对齐 NestJS @Cron('*/10 * * * * *')）
  // 独立定时任务，不看健康检查 cronEnabled——手动健康检查/质量检查产生的日志也要落 CH（对齐 NestJS：flush 与健康检查配置无关）
  // 重入保护；CH 不可用/失败回填不丢（到上限才丢打 warn）；buffer 空时为 no-op
  @Scheduled(fixedRate = 10_000)
  public void flushProxyStatsToClickHouse() {
    if (!flushingCh.compareAndSet(false, true)) return;
    try {
      List<ProxyStatsChService.RequestLogEntry> requestBatch = drainRequests();
      List<ProxyStatsChService.SwitchLogEntry> switchBatch = drainSwitches();
      if (!requestBatch.isEmpty()) {
        try {
          statsCh.insertRequestLogs(requestBatch);
        } catch (Exception e) {
          log.error("[proxy] 代理请求日志 CH flush 失败，回填 {} 条", requestBatch.size(), e);
          refillRequests(requestBatch);
        }
      }
      if (!switchBatch.isEmpty()) {
        try {
          statsCh.insertSwitchLogs(switchBatch);
        } catch (Exception e) {
          log.error("[proxy] 切换日志 CH flush 失败，回填 {} 条", switchBatch.size(), e);
          refillSwitches(switchBatch);
        }
      }
    } finally {
      flushingCh.set(false);
    }
  }

  // shutdown 同步落盘：最后一次尝试写 CH，失败则记日志（数据丢失），对齐 NestJS drainClickHouseSync
  @PreDestroy
  public void drainClickHouseSync() {
    List<ProxyStatsChService.RequestLogEntry> requestBatch = drainRequests();
    List<ProxyStatsChService.SwitchLogEntry> switchBatch = drainSwitches();
    if (!requestBatch.isEmpty()) {
      try {
        statsCh.insertRequestLogs(requestBatch);
      } catch (Exception e) {
        log.error("[proxy] shutdown 请求日志落盘失败 ({} 条丢失)", requestBatch.size(), e);
      }
    }
    if (!switchBatch.isEmpty()) {
      try {
        statsCh.insertSwitchLogs(switchBatch);
      } catch (Exception e) {
        log.error("[proxy] shutdown 切换日志落盘失败 ({} 条丢失)", switchBatch.size(), e);
      }
    }
  }

  // 取出当前请求 buffer 全量并清空（计数同步归零）
  private List<ProxyStatsChService.RequestLogEntry> drainRequests() {
    List<ProxyStatsChService.RequestLogEntry> batch = new ArrayList<>();
    ProxyStatsChService.RequestLogEntry e;
    while ((e = requestLogRing.poll()) != null) {
      batch.add(e);
      requestLogSize.decrementAndGet();
    }
    return batch;
  }

  private List<ProxyStatsChService.SwitchLogEntry> drainSwitches() {
    List<ProxyStatsChService.SwitchLogEntry> batch = new ArrayList<>();
    ProxyStatsChService.SwitchLogEntry e;
    while ((e = switchLogBuffer.poll()) != null) {
      batch.add(e);
      switchLogSize.decrementAndGet();
    }
    return batch;
  }

  // flush 失败回填：把整批塞回队头容量内（已超上限的丢弃，对齐 NestJS slice 到 LIMIT）
  private void refillRequests(List<ProxyStatsChService.RequestLogEntry> batch) {
    for (ProxyStatsChService.RequestLogEntry e : batch) {
      if (requestLogSize.get() >= REQUEST_LOG_RING_LIMIT) {
        log.warn("[proxy] 请求日志 buffer 已满，丢弃回填数据");
        return;
      }
      requestLogRing.add(e);
      requestLogSize.incrementAndGet();
    }
  }

  private void refillSwitches(List<ProxyStatsChService.SwitchLogEntry> batch) {
    for (ProxyStatsChService.SwitchLogEntry e : batch) {
      if (switchLogSize.get() >= SWITCH_LOG_BUFFER_LIMIT) {
        log.warn("[proxy] 切换日志 buffer 已满，丢弃回填数据");
        return;
      }
      switchLogBuffer.add(e);
      switchLogSize.incrementAndGet();
    }
  }

  // 内部辅助：JSON 数字 → Integer
  private static Integer toInt(Object v) {
    if (v == null) return null;
    if (v instanceof Number n) return n.intValue();
    return Integer.valueOf(String.valueOf(v));
  }
}
