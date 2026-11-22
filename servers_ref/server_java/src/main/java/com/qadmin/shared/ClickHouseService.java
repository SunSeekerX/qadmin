package com.qadmin.shared;

import java.net.URI;
import java.net.URLEncoder;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.StandardCharsets;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.concurrent.atomic.AtomicBoolean;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.ClickHouseUnavailableException;
import com.qadmin.config.AppProperties;
import jakarta.annotation.PostConstruct;
import jakarta.annotation.PreDestroy;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// 共享 ClickHouse 客户端（HTTP 接口，端口 8123，零 native 依赖，对齐 NestJS shared/clickhouse.service.ts）
// 走 HTTP POST + FORMAT JSONEachRow 拿 JSON；连接参数读 AppProperties（env CLICKHOUSE_URL/USER/PASSWORD/DATABASE）。
// CH 弱依赖化（仅分析库，随时可丢，禁止业务依赖）：
//   - url 空 → 永久 disabled（静态条件，无需重探活）
//   - 启动探活失败不阻塞启动，后台 30s 重试探活直到成功（单向 false→true，瞬时失败不回翻）
//   - 未就绪期间 query/command 快速抛 ClickHouseUnavailableException（与运行中 CH 故障同一错误形态）
@Service
public class ClickHouseService {

  private static final Logger log = LoggerFactory.getLogger(ClickHouseService.class);
  // 统计读查询超时 8s：CH 仅用于分析(可丢)，故障/过载时快速失败降级，不被长查询拖垮请求
  private static final Duration READ_TIMEOUT = Duration.ofSeconds(8);
  // DDL/command 超时 30s（建表/补列可能慢）
  private static final Duration COMMAND_TIMEOUT = Duration.ofSeconds(30);
  // 探活超时 5s：启动期/后台重试都快速判定，不让 CH 故障拖慢启动
  private static final Duration PROBE_TIMEOUT = Duration.ofSeconds(5);

  private final AppProperties props;
  private final ObjectMapper mapper;
  // 单例 HttpClient（连接超时 10s）
  private final HttpClient http = HttpClient.newBuilder().connectTimeout(Duration.ofSeconds(10)).build();
  // 弱依赖可用性：单向 false→true（对齐 NestJS available 语义）
  private final AtomicBoolean available = new AtomicBoolean(false);
  // url 空 → 永久禁用，不探活
  private volatile boolean configured = false;
  private volatile Thread probeThread;

  public ClickHouseService(AppProperties props, ObjectMapper mapper) {
    this.props = props;
    this.mapper = mapper;
  }

  @PostConstruct
  public void init() {
    String url = props.getClickhouseUrl();
    if (url == null || url.isBlank()) {
      log.info("ClickHouse 未配置 CLICKHOUSE_URL，CH 统计/管理功能降级（不可用）");
      return;
    }
    configured = true;
    if (probe()) {
      log.info("ClickHouse 连接成功");
      return;
    }
    // 启动期 CH 不可用不阻塞启动：后台 30s 重探活，恢复后自愈（对齐 NestJS clickhouse.service 30s 重试）
    log.warn("ClickHouse 暂不可用，服务继续启动，后台 30s 间隔重试探活");
    probeThread = new Thread(this::retryProbe, "clickhouse-probe");
    probeThread.setDaemon(true);
    probeThread.start();
  }

  @PreDestroy
  public void destroy() {
    Thread t = probeThread;
    if (t != null) t.interrupt();
  }

  // 探活一次：SELECT 1 成功即置 available（单向 false→true）
  private boolean probe() {
    try {
      execRaw("SELECT 1", PROBE_TIMEOUT, false);
      available.set(true);
      return true;
    } catch (Exception e) {
      log.error("ClickHouse 探活失败: {}", e.getMessage());
      return false;
    }
  }

  // 后台每 30s 重探活直到成功
  private void retryProbe() {
    while (!Thread.currentThread().isInterrupted()) {
      try {
        Thread.sleep(30_000);
      } catch (InterruptedException e) {
        Thread.currentThread().interrupt();
        return;
      }
      if (probe()) {
        log.info("ClickHouse 重连成功");
        return;
      }
    }
  }

  // 是否就绪（已配置 + 探活通）。proxy stats 等"软降级返回空结构"的调用据此判断
  public boolean isAvailable() {
    return configured && available.get();
  }

  // 查询：返回 List<Map>，每行一个有序 map（对齐 NestJS query<T>）。未就绪/失败抛 ClickHouseUnavailableException。
  // sql 用 {name:Type} 占位 + params（CH HTTP query parameters，param_<name> 传值），防注入
  public List<Map<String, Object>> query(String sql, Map<String, Object> params) {
    if (!isAvailable()) throw new ClickHouseUnavailableException();
    try {
      String body = execRaw(sql + " FORMAT JSONEachRow", READ_TIMEOUT, true, params);
      return parseJsonEachRow(body);
    } catch (ClickHouseUnavailableException e) {
      throw e;
    } catch (Exception e) {
      log.error("ClickHouse 查询失败: {}", sql.length() > 200 ? sql.substring(0, 200) : sql, e);
      throw new ClickHouseUnavailableException();
    }
  }

  public List<Map<String, Object>> query(String sql) {
    return query(sql, Map.of());
  }

  // 执行 DDL / 无返回值命令。未就绪抛 unavailable；执行失败原样抛出（executeDdl 逐条 catch 收集错误）
  public void command(String sql) {
    if (!isAvailable()) throw new ClickHouseUnavailableException();
    try {
      execRaw(sql, COMMAND_TIMEOUT, false);
    } catch (ClickHouseUnavailableException e) {
      throw e;
    } catch (RuntimeException e) {
      throw e;
    } catch (Exception e) {
      throw new RuntimeException(e.getMessage(), e);
    }
  }

  public void frontendCommand(String sql, Map<String,Object> params) {
    if (!isAvailable()) throw new ClickHouseUnavailableException();
    try { execRaw(sql, READ_TIMEOUT, false, params); }
    catch (Exception e) { throw new RuntimeException("Frontend ClickHouse write failed", e); }
  }
  public void frontendInsert(String table, List<Map<String,Object>> rows) {
    if(rows.isEmpty()) return;
    if(!List.of("mon_frontend_event","mon_frontend_hourly","mon_frontend_hour_commit").contains(table)) throw new IllegalArgumentException("Telemetry table");
    try { StringBuilder body=new StringBuilder("INSERT INTO "+table+" FORMAT JSONEachRow\n");for(var row:rows)body.append(mapper.writeValueAsString(row)).append('\n');frontendCommand(body.toString(),Map.of()); }
    catch (Exception e) { throw new RuntimeException("Frontend ClickHouse insert failed",e); }
  }

  // 核心 HTTP 外呼：POST sql 到 CH HTTP 接口。expectBody=true 时返回响应正文，否则丢弃。
  private String execRaw(String sql, Duration timeout, boolean expectBody) throws Exception {
    return execRaw(sql, timeout, expectBody, Map.of());
  }

  private String execRaw(String sql, Duration timeout, boolean expectBody, Map<String, Object> params) throws Exception {
    StringBuilder qs = new StringBuilder(props.getClickhouseUrl());
    qs.append(props.getClickhouseUrl().contains("?") ? '&' : '?');
    qs.append("database=").append(enc(props.getClickhouseDatabase() == null ? "" : props.getClickhouseDatabase()));
    // date_time_input_format=best_effort 对齐 NestJS clickhouse_settings，宽松解析时间字符串
    qs.append("&date_time_input_format=best_effort");
    if (params != null) {
      for (Map.Entry<String, Object> e : params.entrySet()) {
        qs.append("&param_").append(enc(e.getKey())).append('=').append(enc(String.valueOf(e.getValue())));
      }
    }

    HttpRequest.Builder builder = HttpRequest.newBuilder(URI.create(qs.toString()))
        .timeout(timeout)
        .header("Content-Type", "text/plain; charset=utf-8")
        .POST(HttpRequest.BodyPublishers.ofString(sql, StandardCharsets.UTF_8));
    String user = props.getClickhouseUser();
    if (user != null && !user.isBlank()) builder.header("X-ClickHouse-User", user);
    String pwd = props.getClickhousePassword();
    if (pwd != null && !pwd.isEmpty()) builder.header("X-ClickHouse-Key", pwd);

    HttpResponse<String> res = http.send(builder.build(), HttpResponse.BodyHandlers.ofString(StandardCharsets.UTF_8));
    if (res.statusCode() < 200 || res.statusCode() >= 300) {
      String b = res.body();
      throw new RuntimeException("ClickHouse HTTP " + res.statusCode() + ": "
          + (b != null && b.length() > 300 ? b.substring(0, 300) : b));
    }
    return expectBody ? res.body() : null;
  }

  // 解析 JSONEachRow：每行一个 JSON 对象。保持列顺序（LinkedHashMap）
  private List<Map<String, Object>> parseJsonEachRow(String body) throws Exception {
    List<Map<String, Object>> rows = new ArrayList<>();
    if (body == null || body.isBlank()) return rows;
    for (String line : body.split("\n")) {
      String trimmed = line.trim();
      if (trimmed.isEmpty()) continue;
      JsonNode node = mapper.readTree(trimmed);
      @SuppressWarnings("unchecked")
      Map<String, Object> row = mapper.convertValue(node, java.util.LinkedHashMap.class);
      rows.add(row);
    }
    return rows;
  }

  private static String enc(String s) {
    return URLEncoder.encode(s, StandardCharsets.UTF_8);
  }
}
