package com.qadmin.modules.monitor.server;

import java.io.BufferedReader;
import java.io.FileReader;
import java.lang.management.ManagementFactory;
import java.lang.management.MemoryMXBean;
import java.lang.management.RuntimeMXBean;
import java.math.BigDecimal;
import java.math.RoundingMode;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.Instant;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.Enumeration;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Properties;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.monitor.WorkerSnapshotService;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.dao.DataAccessException;
import org.springframework.data.redis.connection.RedisConnection;
import org.springframework.jdbc.core.JdbcTemplate;
import org.springframework.stereotype.Service;

// 系统监控服务（server/dashboard/cache/redis-memory/资源）
// 端点字段严格对齐 server_go monitor_service.go：cpu/mem/sys/sysFiles/node camelCase，uptime 中文"%d天%d小时%d分钟"
// MySQL 状态用 SHOW GLOBAL STATUS / SHOW VARIABLES，Redis 用 INFO，磁盘/CPU/系统内存读 /proc，JVM 堆用 MemoryMXBean
@Service
public class MonitorService {

  private static final Logger log = LoggerFactory.getLogger(MonitorService.class);

  // Redis 内存快照采样上限/TopN（对齐 Go sampleRedisMemorySnapshot）
  private static final int MEM_SAMPLE_SIZE = 200;
  private static final int MEM_TOP_N = 30;

  private final JdbcTemplate jdbc;
  private final RedisService redis;
  private final ObjectMapper mapper;
  private final WorkerSnapshotService workerSnapshot;
  private final AppProperties props;

  // 进程启动毫秒时间戳（JVM RuntimeMXBean.getStartTime 即进程启动）
  private final long startTimeMs;
  private final MemoryMXBean memoryBean = ManagementFactory.getMemoryMXBean();

  public MonitorService(JdbcTemplate jdbc, RedisService redis, ObjectMapper mapper,
                        WorkerSnapshotService workerSnapshot, AppProperties props) {
    this.jdbc = jdbc;
    this.redis = redis;
    this.mapper = mapper;
    this.workerSnapshot = workerSnapshot;
    this.props = props;
    this.startTimeMs = ManagementFactory.getRuntimeMXBean().getStartTime();
  }

  public AppProperties getAppProperties() {
    return props;
  }

  // ========== Dashboard 聚合 ==========

  // GET /monitor/dashboard：server + mysql + redis + process + cluster
  public Map<String, Object> getDashboard() {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("server", getServerInfo());
    result.put("mysql", getMysqlStatus());
    result.put("redis", getRedisInfoPayload());
    result.put("process", getProcessInfo());
    result.put("cluster", workerSnapshot.getAllWorkerMetrics());
    return result;
  }

  // ========== Server Info ==========

  // GET /monitor/server：cpu/mem/sys/sysFiles/node
  public Map<String, Object> getServerInfo() {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("cpu", getCpuInfo());
    result.put("mem", getMemInfo());
    result.put("sys", getSysInfo());
    result.put("sysFiles", getDiskInfo());
    result.put("node", getNodeRuntime());
    return result;
  }

  // CPU：brand/cpuNum/physicalCores/used/sys/free（两次 /proc/stat 采样算占用）
  private Map<String, Object> getCpuInfo() {
    int cores = Runtime.getRuntime().availableProcessors();
    double[] usage = readCpuUsagePercent();
    Map<String, Object> cpu = new LinkedHashMap<>();
    cpu.put("brand", readCpuBrand());
    cpu.put("cpuNum", cores);
    cpu.put("physicalCores", cores);
    cpu.put("used", fmt2(usage[0]));
    cpu.put("sys", fmt2(usage[1]));
    cpu.put("free", fmt2(usage[2]));
    return cpu;
  }

  // 内存：系统级，读 /proc/meminfo（total/used/free/usage，GB 两位）
  private Map<String, Object> getMemInfo() {
    long[] mem = readProcMeminfo();
    long total = mem[0];
    long free = mem[1];
    long available = mem[2];
    long used = total - available;
    double usage = total > 0 ? (double) used / total * 100 : 0;
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("total", toGB(total));
    result.put("used", toGB(used));
    result.put("free", toGB(free));
    result.put("usage", fmt2(usage));
    return result;
  }

  // 系统信息：computerName/osName/computerIp/osArch
  private Map<String, Object> getSysInfo() {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("computerName", resolveHostname());
    result.put("osName", System.getProperty("os.name"));
    result.put("computerIp", getLocalIp());
    result.put("osArch", System.getProperty("os.arch"));
    return result;
  }

  // 磁盘：读 /proc/mounts 聚合真实文件系统，statfs 取容量（对齐 Go getDiskInfo）
  private List<Map<String, Object>> getDiskInfo() {
    List<Map<String, Object>> disks = new ArrayList<>();
    Path mounts = Path.of("/proc/mounts");
    if (!Files.exists(mounts)) {
      // 非 Linux 兜底：用 java.io.File roots
      for (java.io.File root : java.io.File.listRoots()) {
        long totalBytes = root.getTotalSpace();
        long freeBytes = root.getFreeSpace();
        long usedBytes = totalBytes - freeBytes;
        double usage = totalBytes > 0 ? (double) usedBytes / totalBytes * 100 : 0;
        Map<String, Object> disk = new LinkedHashMap<>();
        disk.put("dirName", root.getPath());
        disk.put("sysTypeName", "");
        disk.put("typeName", root.getPath());
        disk.put("total", toGB(totalBytes));
        disk.put("free", toGB(freeBytes));
        disk.put("used", toGB(usedBytes));
        disk.put("usage", fmt2(usage));
        disks.add(disk);
      }
      return disks;
    }
    // 真实文件系统类型集合（对齐 Go realFsTypes）
    java.util.Set<String> realFs = java.util.Set.of(
        "ext4", "ext3", "ext2", "xfs", "btrfs", "ntfs", "vfat", "fat32",
        "apfs", "hfs", "hfsplus", "zfs", "ufs", "jfs", "reiserfs", "f2fs", "exfat");
    // 同一设备取最贴近根的挂载点：段数最少，再字典序
    Map<String, String[]> best = new HashMap<>();
    try (BufferedReader reader = Files.newBufferedReader(mounts)) {
      String line;
      while ((line = reader.readLine()) != null) {
        String[] fields = line.split("\\s+");
        if (fields.length < 3) continue;
        String device = unescapeMount(fields[0]);
        String mountPoint = unescapeMount(fields[1]);
        String fsType = fields[2];
        if (!realFs.contains(fsType.toLowerCase())) continue;
        java.io.File mp = new java.io.File(mountPoint);
        if (!mp.isDirectory()) continue;
        String[] prev = best.get(device);
        if (prev == null || preferMount(mountPoint, prev[0])) {
          best.put(device, new String[]{mountPoint, fsType});
        }
      }
    } catch (Exception e) {
      log.warn("[monitor] 读取 /proc/mounts 失败", e);
    }
    List<String> devices = new ArrayList<>(best.keySet());
    Collections.sort(devices);
    for (String device : devices) {
      String[] m = best.get(device);
      java.io.File mp = new java.io.File(m[0]);
      long totalBytes = mp.getTotalSpace();
      long freeBytes = mp.getFreeSpace();
      if (totalBytes == 0) continue;
      long usedBytes = totalBytes - freeBytes;
      double usage = (double) usedBytes / totalBytes * 100;
      Map<String, Object> disk = new LinkedHashMap<>();
      disk.put("dirName", device);
      disk.put("sysTypeName", m[1]);
      disk.put("typeName", m[0]);
      disk.put("total", toGB(totalBytes));
      disk.put("free", toGB(freeBytes));
      disk.put("used", toGB(usedBytes));
      disk.put("usage", fmt2(usage));
      disks.add(disk);
    }
    if (disks.isEmpty()) {
      java.io.File root = new java.io.File("/");
      long totalBytes = root.getTotalSpace();
      long freeBytes = root.getFreeSpace();
      long usedBytes = totalBytes - freeBytes;
      double usage = totalBytes > 0 ? (double) usedBytes / totalBytes * 100 : 0;
      Map<String, Object> disk = new LinkedHashMap<>();
      disk.put("dirName", "/");
      disk.put("sysTypeName", "rootfs");
      disk.put("typeName", "/");
      disk.put("total", toGB(totalBytes));
      disk.put("free", toGB(freeBytes));
      disk.put("used", toGB(usedBytes));
      disk.put("usage", fmt2(usage));
      disks.add(disk);
    }
    return disks;
  }

  // 运行时信息（对齐 Go node 字段）：version/uptime(中文)/cwd/numGoroutine(JVM 线程数)/loadAvg
  private Map<String, Object> getNodeRuntime() {
    long uptimeSecs = (System.currentTimeMillis() - startTimeMs) / 1000;
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("version", System.getProperty("java.version"));
    result.put("uptime", uptimeText(uptimeSecs));
    result.put("cwd", System.getProperty("user.dir"));
    result.put("numGoroutine", ManagementFactory.getThreadMXBean().getThreadCount());
    result.put("loadAvg", readLoadAvg());
    return result;
  }

  // ========== MySQL Status ==========

  public Map<String, Object> getMysqlStatus() {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("version", "");
    result.put("uptime", "");
    result.put("uptimeSeconds", 0);
    result.put("connections", 0);
    result.put("maxConnections", 0);
    result.put("threadsRunning", 0);
    result.put("queries", 0);
    result.put("slowQueries", 0);
    result.put("tableCount", 0);

    try {
      String version = jdbc.queryForObject("SELECT VERSION()", String.class);
      result.put("version", version);
    } catch (DataAccessException e) {
      log.warn("[monitor] 获取 MySQL 版本失败", e);
    }

    try {
      List<Map<String, Object>> rows = jdbc.queryForList(
          "SHOW GLOBAL STATUS WHERE Variable_name IN ('Uptime','Threads_connected','Threads_running','Questions','Slow_queries')");
      for (Map<String, Object> row : rows) {
        String name = String.valueOf(row.get("Variable_name"));
        int val = parseInt(String.valueOf(row.get("Value")));
        switch (name) {
          case "Uptime" -> {
            result.put("uptimeSeconds", val);
            result.put("uptime", uptimeText(val));
          }
          case "Threads_connected" -> result.put("connections", val);
          case "Threads_running" -> result.put("threadsRunning", val);
          case "Questions" -> result.put("queries", val);
          case "Slow_queries" -> result.put("slowQueries", val);
          default -> { }
        }
      }
    } catch (DataAccessException e) {
      log.warn("[monitor] 获取 MySQL 状态变量失败", e);
    }

    try {
      List<Map<String, Object>> rows = jdbc.queryForList("SHOW VARIABLES LIKE 'max_connections'");
      if (!rows.isEmpty()) {
        result.put("maxConnections", parseInt(String.valueOf(rows.get(0).get("Value"))));
      }
    } catch (DataAccessException e) {
      log.warn("[monitor] 获取 MySQL 最大连接数失败", e);
    }

    try {
      Integer count = jdbc.queryForObject(
          "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema = DATABASE()", Integer.class);
      result.put("tableCount", count == null ? 0 : count);
    } catch (DataAccessException e) {
      log.warn("[monitor] 获取 MySQL 表数量失败", e);
    }

    return result;
  }

  // ========== Redis Info ==========

  // GET /monitor/cache：dbSize + commandStats(命中成功/失败) + info(摘要字段)
  public Map<String, Object> getRedisInfoPayload() {
    Map<String, Object> result = new LinkedHashMap<>();
    long dbSize = 0;
    try {
      Long size = redis.dbSize();
      dbSize = size == null ? 0 : size;
    } catch (Exception e) {
      log.warn("[monitor] 获取 Redis DBSIZE 失败", e);
    }
    result.put("dbSize", dbSize);

    Map<String, String> info = readRedisInfo(null);
    int hits = parseInt(info.getOrDefault("keyspace_hits", "0"));
    int misses = parseInt(info.getOrDefault("keyspace_misses", "0"));
    List<Map<String, Object>> commandStats = new ArrayList<>();
    commandStats.add(Map.of("name", "命中成功", "value", hits));
    commandStats.add(Map.of("name", "命中失败", "value", misses));
    result.put("commandStats", commandStats);

    String maxMem = info.getOrDefault("maxmemory_human", "");
    if (maxMem.isEmpty()) maxMem = "0B";
    Map<String, Object> detail = new LinkedHashMap<>();
    detail.put("redis_version", info.getOrDefault("redis_version", ""));
    detail.put("redis_mode", info.getOrDefault("redis_mode", ""));
    detail.put("tcp_port", info.getOrDefault("tcp_port", ""));
    detail.put("connected_clients", info.getOrDefault("connected_clients", ""));
    detail.put("uptime_in_days", info.getOrDefault("uptime_in_days", ""));
    detail.put("used_memory_human", info.getOrDefault("used_memory_human", ""));
    detail.put("used_cpu_user_children", info.getOrDefault("used_cpu_user_children", ""));
    detail.put("maxmemory_human", maxMem);
    detail.put("aof_enabled", info.getOrDefault("aof_enabled", ""));
    detail.put("rdb_last_bgsave_status", info.getOrDefault("rdb_last_bgsave_status", ""));
    detail.put("instantaneous_input_kbps", info.getOrDefault("instantaneous_input_kbps", ""));
    detail.put("instantaneous_output_kbps", info.getOrDefault("instantaneous_output_kbps", ""));
    result.put("info", detail);
    return result;
  }

  // ========== Process Info ==========

  // dashboard.process：JVM 堆/内存/线程/GC/uptime（字段对齐 Go ProcessInfo）
  public Map<String, Object> getProcessInfo() {
    var heap = memoryBean.getHeapMemoryUsage();
    var nonHeap = memoryBean.getNonHeapMemoryUsage();
    long rss = readProcessRssBytes();
    long[] gc = readGcSummary();
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("memoryRss", rss);
    result.put("heapUsed", heap.getUsed());
    result.put("heapTotal", heap.getCommitted());
    result.put("heapSys", nonHeap.getCommitted());
    result.put("numGoroutine", ManagementFactory.getThreadMXBean().getThreadCount());
    result.put("numGC", gc[0]);
    result.put("gcPauseTotal", gc[1] * 1_000_000L);
    result.put("uptime", (int) ((System.currentTimeMillis() - startTimeMs) / 1000));
    return result;
  }

  // ========== 资源监控：表大小 ==========

  // GET /monitor/resource/table-sizes：优先读快照表，缺失则降级 information_schema
  public List<Map<String, Object>> getLatestTableSizes() {
    try {
      java.sql.Timestamp snapshotAt = jdbc.queryForObject(
          "SELECT MAX(snapshot_at) FROM sys_table_size_snapshot", java.sql.Timestamp.class);
      if (snapshotAt != null) {
        List<Map<String, Object>> snapshots = jdbc.queryForList(
            "SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows, "
                + "data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb "
                + "FROM sys_table_size_snapshot WHERE snapshot_at = ? "
                + "ORDER BY CAST(data_size_mb AS DECIMAL(12,2)) DESC, table_name ASC",
            snapshotAt);
        if (!snapshots.isEmpty()) return snapshots;
      }
    } catch (DataAccessException e) {
      // 快照表不存在（init.sql 未建）属正常，降级 information_schema
      log.debug("[monitor] 表大小快照表不可用，降级 information_schema: {}", e.getMessage());
    }
    return fallbackTableSizes();
  }

  private List<Map<String, Object>> fallbackTableSizes() {
    List<Map<String, Object>> result = new ArrayList<>();
    try {
      List<Map<String, Object>> tables = jdbc.queryForList(
          "SELECT TABLE_NAME AS tableName, DATA_LENGTH AS dataLength, INDEX_LENGTH AS indexLength, "
              + "TABLE_ROWS AS tableRows FROM information_schema.TABLES "
              + "WHERE TABLE_SCHEMA = DATABASE() ORDER BY DATA_LENGTH DESC, TABLE_NAME ASC");
      for (Map<String, Object> table : tables) {
        double dataLen = toDouble(table.get("dataLength"));
        double indexLen = toDouble(table.get("indexLength"));
        Map<String, Object> row = new LinkedHashMap<>();
        row.put("tableName", String.valueOf(table.get("tableName")));
        row.put("tableRows", String.valueOf(table.get("tableRows") == null ? 0 : table.get("tableRows")));
        row.put("dataSizeMb", fmt2(dataLen / (1024 * 1024)));
        row.put("indexSizeMb", fmt2(indexLen / (1024 * 1024)));
        result.add(row);
      }
    } catch (DataAccessException e) {
      log.warn("[monitor] 降级查询表大小失败", e);
    }
    return result;
  }

  // GET /monitor/resource/table-sizes/trend：从快照表读趋势，缺失返回空
  public List<Map<String, Object>> getTableSizeTrend(String tableName, int days) {
    if (days < 1) days = 7;
    try {
      java.time.LocalDateTime cutoff = java.time.LocalDateTime.now(ZoneOffset.UTC).minusDays(days);
      return jdbc.queryForList(
          "SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows, "
              + "data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb "
              + "FROM sys_table_size_snapshot WHERE table_name = ? AND snapshot_at > ? "
              + "ORDER BY snapshot_at ASC",
          tableName, cutoff);
    } catch (DataAccessException e) {
      log.debug("[monitor] 表大小趋势不可用 table={}: {}", tableName, e.getMessage());
      return new ArrayList<>();
    }
  }

  // 采集表大小快照写 sys_table_size_snapshot（资源采集 cron 调用，对齐 Rust collect_table_sizes）
  // SHOW TABLE STATUS 取每表 Data_length/Index_length/Rows，批量 INSERT，清理超 30 天旧数据
  public void collectTableSizes() {
    List<Map<String, Object>> rows;
    try {
      rows = jdbc.queryForList("SHOW TABLE STATUS");
    } catch (DataAccessException e) {
      log.warn("[monitor] SHOW TABLE STATUS 失败", e);
      return;
    }
    java.time.LocalDateTime now = java.time.LocalDateTime.now(ZoneOffset.UTC);

    // 批量 INSERT（按 1000 分片防超 max_allowed_packet）
    List<Object[]> batch = new ArrayList<>();
    for (Map<String, Object> row : rows) {
      String name = String.valueOf(row.get("Name"));
      double dataLen = toDouble(row.get("Data_length"));
      double indexLen = toDouble(row.get("Index_length"));
      long tableRows = (long) toDouble(row.get("Rows"));
      batch.add(new Object[]{now, name, String.valueOf(tableRows),
          fmt2(dataLen / (1024 * 1024)), fmt2(indexLen / (1024 * 1024))});
    }
    String insertSql = "INSERT INTO sys_table_size_snapshot "
        + "(snapshot_at, table_name, table_rows, data_size_mb, index_size_mb) VALUES (?, ?, ?, ?, ?)";
    try {
      for (int i = 0; i < batch.size(); i += 1000) {
        jdbc.batchUpdate(insertSql, batch.subList(i, Math.min(i + 1000, batch.size())));
      }
    } catch (DataAccessException e) {
      log.warn("[monitor] 写表大小快照失败（快照表可能未建）", e);
      return;
    }

    // 清理 30 天前旧快照
    try {
      jdbc.update("DELETE FROM sys_table_size_snapshot WHERE snapshot_at < ?", now.minusDays(30));
    } catch (DataAccessException e) {
      log.warn("[monitor] 清理表大小旧快照失败", e);
    }
    log.debug("[monitor] 采集 {} 张表大小快照", batch.size());
  }

  // ========== 资源监控：Redis 内存快照 ==========

  // GET /monitor/resource/redis-memory：取列表头（最新一次采样）
  public Map<String, Object> getLatestRedisMemory() {
    List<String> items = redis.lRange(SysRedisKeys.SYS_MEM_SNAPSHOT, 0, 0);
    if (items != null && !items.isEmpty()) {
      try {
        return mapper.readValue(items.get(0), Map.class);
      } catch (Exception e) {
        log.warn("[monitor] 解析 Redis 内存快照失败", e);
      }
    }
    return null;
  }

  // GET /monitor/resource/redis-memory/history：取最近 limit 条（去掉 topKeys/prefixStats 明细）
  public List<Map<String, Object>> getRedisMemoryHistory(long limit) {
    if (limit < 1) limit = 24;
    List<String> items = redis.lRange(SysRedisKeys.SYS_MEM_SNAPSHOT, 0, limit - 1);
    List<Map<String, Object>> result = new ArrayList<>();
    if (items == null) return result;
    for (String item : items) {
      try {
        Map<String, Object> snapshot = mapper.readValue(item, Map.class);
        snapshot.remove("topKeys");
        snapshot.remove("prefixStats");
        result.add(snapshot);
      } catch (Exception e) {
        log.warn("[monitor] 解析 Redis 内存历史项失败", e);
      }
    }
    return result;
  }

  // 冷启动若无快照则采集一次（写 SYS_MEM_SNAPSHOT 列表）
  public void warmRedisMemorySnapshot() {
    if (getLatestRedisMemory() == null) {
      try {
        sampleRedisMemorySnapshot();
      } catch (Exception e) {
        log.warn("[monitor] 冷启动采集 Redis 内存快照失败", e);
      }
    }
  }

  // SCAN 采样 keys，MEMORY USAGE/TYPE/TTL，TopN + 前缀聚合，LPUSH 列表保留 MEM_SNAPSHOT_MAX 条
  public Map<String, Object> sampleRedisMemorySnapshot() {
    Map<String, String> info = readRedisInfo("memory");
    long usedMemory = parseLong(info.getOrDefault("used_memory", "0"));
    String usedMemoryHuman = info.getOrDefault("used_memory_human", "");
    if (usedMemoryHuman.isEmpty()) usedMemoryHuman = "0B";
    long dbSize;
    Long sizeVal = redis.dbSize();
    dbSize = sizeVal == null ? 0 : sizeVal;

    List<Map<String, Object>> keySizes = new ArrayList<>();
    Map<String, long[]> prefixTotals = new LinkedHashMap<>();

    List<String> sampled = redis.scan("*", 100);
    for (String key : sampled) {
      if (keySizes.size() >= MEM_SAMPLE_SIZE) break;
      long bytes = memoryUsage(key);
      String type = typeOf(key);
      long ttl = ttlOf(key);
      Map<String, Object> entry = new LinkedHashMap<>();
      entry.put("key", key);
      entry.put("bytes", bytes);
      entry.put("type", type);
      entry.put("ttl", ttl);
      keySizes.add(entry);

      String[] parts = key.split(":");
      String prefix = parts.length >= 2 ? parts[0] + ":" + parts[1] : parts[0];
      long[] stat = prefixTotals.computeIfAbsent(prefix, k -> new long[2]);
      stat[0] += 1;
      stat[1] += bytes;
    }

    keySizes.sort(Comparator.comparingLong((Map<String, Object> m) -> (long) m.get("bytes")).reversed());
    if (keySizes.size() > MEM_TOP_N) keySizes = new ArrayList<>(keySizes.subList(0, MEM_TOP_N));

    List<Map<String, Object>> prefixStats = new ArrayList<>();
    for (Map.Entry<String, long[]> e : prefixTotals.entrySet()) {
      Map<String, Object> stat = new LinkedHashMap<>();
      stat.put("prefix", e.getKey());
      stat.put("count", (int) e.getValue()[0]);
      stat.put("totalBytes", e.getValue()[1]);
      prefixStats.add(stat);
    }
    prefixStats.sort(Comparator.comparingLong((Map<String, Object> m) -> (long) m.get("totalBytes")).reversed());
    if (prefixStats.size() > MEM_TOP_N) prefixStats = new ArrayList<>(prefixStats.subList(0, MEM_TOP_N));

    Map<String, Object> snapshot = new LinkedHashMap<>();
    snapshot.put("snapshotAt", DateTimeFormatter.ISO_INSTANT.format(Instant.now()));
    snapshot.put("totalKeys", dbSize);
    snapshot.put("usedMemory", usedMemory);
    snapshot.put("usedMemoryHuman", usedMemoryHuman);
    snapshot.put("sampledKeys", keySizes.size());
    snapshot.put("topKeys", keySizes);
    snapshot.put("prefixStats", prefixStats);

    try {
      String raw = mapper.writeValueAsString(snapshot);
      redis.lPush(SysRedisKeys.SYS_MEM_SNAPSHOT, raw);
      redis.lTrim(SysRedisKeys.SYS_MEM_SNAPSHOT, 0, SysRedisKeys.MEM_SNAPSHOT_MAX - 1);
    } catch (Exception e) {
      log.warn("[monitor] 持久化 Redis 内存快照失败", e);
    }
    return snapshot;
  }

  // ========== 底层辅助 ==========

  // 读 Redis INFO（section 可空，返回字段 map），用 Lettuce 原生连接
  private Map<String, String> readRedisInfo(String section) {
    Map<String, String> result = new HashMap<>();
    try (RedisConnection conn = redis.raw().getConnectionFactory().getConnection()) {
      Properties props = section == null ? conn.serverCommands().info() : conn.serverCommands().info(section);
      if (props != null) {
        for (String name : props.stringPropertyNames()) {
          result.put(name, props.getProperty(name));
        }
      }
    } catch (Exception e) {
      log.warn("[monitor] 获取 Redis INFO 失败", e);
    }
    return result;
  }

  // MEMORY USAGE key
  private long memoryUsage(String key) {
    try (RedisConnection conn = redis.raw().getConnectionFactory().getConnection()) {
      Object res = conn.execute("MEMORY", "USAGE".getBytes(java.nio.charset.StandardCharsets.UTF_8),
          key.getBytes(java.nio.charset.StandardCharsets.UTF_8));
      if (res instanceof Long l) return l;
      if (res instanceof Number n) return n.longValue();
    } catch (Exception e) {
      log.debug("[monitor] MEMORY USAGE 失败 key={}: {}", key, e.getMessage());
    }
    return 0;
  }

  private String typeOf(String key) {
    org.springframework.data.redis.connection.DataType type = redis.raw().type(key);
    return type == null ? "none" : type.code();
  }

  private long ttlOf(String key) {
    Long ttl = redis.raw().getExpire(key);
    return ttl == null ? -1 : ttl;
  }

  // 两次读 /proc/stat 算 CPU 使用率（user/sys/idle 百分比，对齐 Go readCpuUsagePercent）
  private double[] readCpuUsagePercent() {
    long[] t1 = readCpuTimes();
    try {
      Thread.sleep(200);
    } catch (InterruptedException e) {
      Thread.currentThread().interrupt();
    }
    long[] t2 = readCpuTimes();
    double dt = t2[3] - t1[3];
    if (dt == 0) return new double[]{0, 0, 100};
    double user = (t2[0] - t1[0]) / dt * 100;
    double sys = (t2[1] - t1[1]) / dt * 100;
    double idle = (t2[2] - t1[2]) / dt * 100;
    return new double[]{user, sys, idle};
  }

  // 返回 {user(含nice), system, idle(含iowait), total}
  private long[] readCpuTimes() {
    try (BufferedReader reader = new BufferedReader(new FileReader("/proc/stat"))) {
      String line = reader.readLine();
      if (line == null || !line.startsWith("cpu ")) return new long[]{0, 0, 0, 1};
      String[] fields = line.trim().split("\\s+");
      long[] vals = new long[fields.length - 1];
      long total = 0;
      for (int i = 1; i < fields.length; i++) {
        vals[i - 1] = parseLong(fields[i]);
        total += vals[i - 1];
      }
      long user = vals[0] + (vals.length > 1 ? vals[1] : 0);
      long system = vals.length > 2 ? vals[2] : 0;
      long idle = vals.length > 3 ? vals[3] : 0;
      if (vals.length > 4) idle += vals[4];
      return new long[]{user, system, idle, total};
    } catch (Exception e) {
      return new long[]{0, 0, 0, 1};
    }
  }

  private String readCpuBrand() {
    try (BufferedReader reader = new BufferedReader(new FileReader("/proc/cpuinfo"))) {
      String line;
      while ((line = reader.readLine()) != null) {
        if (line.startsWith("model name")) {
          String[] parts = line.split(":", 2);
          if (parts.length == 2) return parts[1].trim();
        }
      }
    } catch (Exception ignored) {
    }
    return "Unknown";
  }

  // 读 /proc/meminfo：返回 {total, free, available}（字节）
  private long[] readProcMeminfo() {
    long total = 0;
    long free = 0;
    long available = 0;
    try (BufferedReader reader = new BufferedReader(new FileReader("/proc/meminfo"))) {
      String line;
      while ((line = reader.readLine()) != null) {
        String[] fields = line.split("\\s+");
        if (fields.length < 2) continue;
        long val = parseLong(fields[1]) * 1024;
        switch (fields[0]) {
          case "MemTotal:" -> total = val;
          case "MemFree:" -> free = val;
          case "MemAvailable:" -> available = val;
          default -> { }
        }
      }
    } catch (Exception ignored) {
    }
    return new long[]{total, free, available};
  }

  private List<Double> readLoadAvg() {
    try {
      String data = Files.readString(Path.of("/proc/loadavg")).trim();
      String[] fields = data.split("\\s+");
      List<Double> result = new ArrayList<>();
      for (int i = 0; i < 3 && i < fields.length; i++) {
        result.add(parseDouble(fields[i]));
      }
      while (result.size() < 3) result.add(0.0);
      return result;
    } catch (Exception e) {
      return List.of(0.0, 0.0, 0.0);
    }
  }

  // 读 /proc/self/status VmRSS（字节）
  private long readProcessRssBytes() {
    try {
      for (String line : Files.readAllLines(Path.of("/proc/self/status"))) {
        if (line.startsWith("VmRSS:")) {
          String[] fields = line.split("\\s+");
          if (fields.length >= 2) return parseLong(fields[1]) * 1024;
        }
      }
    } catch (Exception ignored) {
    }
    return 0;
  }

  // GC 汇总：返回 {总次数, 总耗时ms}
  private long[] readGcSummary() {
    long count = 0;
    long timeMs = 0;
    for (var bean : ManagementFactory.getGarbageCollectorMXBeans()) {
      long c = bean.getCollectionCount();
      long t = bean.getCollectionTime();
      if (c > 0) count += c;
      if (t > 0) timeMs += t;
    }
    return new long[]{count, timeMs};
  }

  // /proc/mounts 八进制转义还原（\040 空格 等）
  private String unescapeMount(String s) {
    if (!s.contains("\\")) return s;
    StringBuilder b = new StringBuilder();
    for (int i = 0; i < s.length(); i++) {
      if (s.charAt(i) == '\\' && i + 3 < s.length()) {
        char c0 = s.charAt(i + 1);
        char c1 = s.charAt(i + 2);
        char c2 = s.charAt(i + 3);
        if (c0 >= '0' && c0 <= '7' && c1 >= '0' && c1 <= '7' && c2 >= '0' && c2 <= '7') {
          b.append((char) (((c0 - '0') << 6) | ((c1 - '0') << 3) | (c2 - '0')));
          i += 3;
          continue;
        }
      }
      b.append(s.charAt(i));
    }
    return b.toString();
  }

  // 段数更少（再字典序）的挂载点更优
  private boolean preferMount(String a, String b) {
    int depthA = mountDepth(a);
    int depthB = mountDepth(b);
    if (depthA != depthB) return depthA < depthB;
    return a.compareTo(b) < 0;
  }

  private int mountDepth(String p) {
    int depth = 0;
    for (String seg : p.split("/")) {
      if (!seg.isEmpty()) depth++;
    }
    return depth;
  }

  private String resolveHostname() {
    String h = System.getenv("HOSTNAME");
    if (h == null || h.isBlank()) h = System.getenv("COMPUTERNAME");
    if (h == null || h.isBlank()) {
      try {
        h = InetAddress.getLocalHost().getHostName();
      } catch (Exception e) {
        h = "unknown";
      }
    }
    return h;
  }

  // 本机 IP（跳过 loopback / link-local）
  private String getLocalIp() {
    String fallback = null;
    try {
      Enumeration<NetworkInterface> interfaces = NetworkInterface.getNetworkInterfaces();
      while (interfaces.hasMoreElements()) {
        NetworkInterface iface = interfaces.nextElement();
        Enumeration<InetAddress> addrs = iface.getInetAddresses();
        while (addrs.hasMoreElements()) {
          InetAddress addr = addrs.nextElement();
          if (addr.isLoopbackAddress() || !(addr instanceof java.net.Inet4Address)) continue;
          if (addr.isLinkLocalAddress()) {
            if (fallback == null) fallback = addr.getHostAddress();
            continue;
          }
          return addr.getHostAddress();
        }
      }
    } catch (Exception ignored) {
    }
    return fallback != null ? fallback : "127.0.0.1";
  }

  // uptime 中文文案（对齐 Go "%d天%d小时%d分钟"）
  private String uptimeText(long seconds) {
    long days = seconds / 86400;
    long hours = (seconds % 86400) / 3600;
    long minutes = (seconds % 3600) / 60;
    return days + "天" + hours + "小时" + minutes + "分钟";
  }

  private String toGB(long bytes) {
    return BigDecimal.valueOf(bytes).divide(BigDecimal.valueOf(1024L * 1024 * 1024), 2, RoundingMode.HALF_UP)
        .toPlainString();
  }

  private String fmt2(double v) {
    return BigDecimal.valueOf(v).setScale(2, RoundingMode.HALF_UP).toPlainString();
  }

  private int parseInt(String s) {
    try {
      return Integer.parseInt(s.trim());
    } catch (Exception e) {
      return 0;
    }
  }

  private long parseLong(String s) {
    try {
      return Long.parseLong(s.trim());
    } catch (Exception e) {
      return 0;
    }
  }

  private double parseDouble(String s) {
    try {
      return Double.parseDouble(s.trim());
    } catch (Exception e) {
      return 0;
    }
  }

  private double toDouble(Object o) {
    if (o == null) return 0;
    if (o instanceof Number n) return n.doubleValue();
    return parseDouble(String.valueOf(o));
  }
}
