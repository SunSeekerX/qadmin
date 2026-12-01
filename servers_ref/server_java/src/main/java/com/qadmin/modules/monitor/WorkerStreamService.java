package com.qadmin.modules.monitor;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.AuthInterceptor;
import com.qadmin.common.ApiException;
import com.qadmin.common.LoginUser;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.system.i18n.BizErrors;
import com.qadmin.modules.system.tenant.TenantService;
import jakarta.annotation.PreDestroy;
import java.io.IOException;
import java.time.Clock;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

@Service
public class WorkerStreamService {
  private static final Logger log = LoggerFactory.getLogger(WorkerStreamService.class);
  private final WorkerSnapshotService snapshots;
  private final AuthInterceptor auth;
  private final ObjectMapper mapper;
  private final TenantService tenants;
  private final AppProperties properties;
  private final Clock clock;
  private final ExecutorService writers = Executors.newVirtualThreadPerTaskExecutor();
  private final Set<Connection> connections = ConcurrentHashMap.newKeySet();
  private volatile boolean stopped;
  private long sampledAt;
  private String cached;

  @Autowired
  public WorkerStreamService(WorkerSnapshotService snapshots, AuthInterceptor auth, ObjectMapper mapper,
                             TenantService tenants, AppProperties properties) {
    this(snapshots, auth, mapper, tenants, properties, Clock.systemUTC());
  }

  WorkerStreamService(WorkerSnapshotService snapshots, AuthInterceptor auth, ObjectMapper mapper,
                      TenantService tenants, AppProperties properties, Clock clock) {
    this.snapshots = snapshots;
    this.auth = auth;
    this.mapper = mapper;
    this.tenants = tenants;
    this.properties = properties;
    this.clock = clock;
  }

  public SseEmitter open(String token, Integer headerTenantId) { return open(token, headerTenantId, new SseEmitter(0L)); }

  SseEmitter open(String token, SseEmitter emitter) { return open(token, null, emitter); }

  synchronized SseEmitter open(String token, Integer headerTenantId, SseEmitter emitter) {
    validate(token, headerTenantId);
    if (stopped) throw new IllegalStateException("Worker stream is stopping");
    Connection connection = new Connection(token, headerTenantId, emitter);
    emitter.onCompletion(connection::remove);
    emitter.onTimeout(connection::close);
    emitter.onError(error -> connection.remove());
    connections.add(connection);
    try {
      if (stopped) connection.close();
      else connection.offer(snapshot());
    } catch (Exception error) {
      connection.close();
      throw new IllegalStateException("Worker snapshot failed", error);
    }
    return emitter;
  }

  private void validate(String token, Integer headerTenantId) {
    LoginUser user = auth.authenticate(token);
    if (!user.isSuperAdmin() && (user.getPermissions() == null || !user.getPermissions().contains("monitor:resource:list"))) {
      throw BizErrors.bizError("FORBIDDEN");
    }
    if (properties.isTenantEnable()) {
      int tenantId = user.getTenantId() == null ? 0 : user.getTenantId();
      if (tenantId != 0 && headerTenantId != null && headerTenantId != tenantId) {
        throw BizErrors.bizError("TENANT_CHANGED");
      }
      tenants.validTenant(tenantId == 0 ? headerTenantId : tenantId);
    }
  }

  private synchronized String snapshot() throws IOException {
    if (cached == null || clock.millis() - sampledAt >= 5000) {
      Map<String, Object> cluster = snapshots.getAllWorkerMetrics();
      cached = mapper.writeValueAsString(Map.of("cluster", Map.of(
          "workers", cluster.get("workers"), "metrics", cluster.get("metrics"), "slots", cluster.get("slots"))));
      sampledAt = clock.millis();
    }
    return cached;
  }

  @Scheduled(fixedDelay = 5000)
  public synchronized void publish() {
    if (stopped || connections.isEmpty()) return;
    try {
      String current = snapshot();
      for (Connection connection : connections) connection.offer(current);
    } catch (Exception error) {
      log.error("Worker stream sampling failed", error);
      for (Connection connection : connections) connection.close();
    }
  }

  @PreDestroy
  public void stop() {
    stopped = true;
    for (Connection connection : connections) connection.close();
    writers.shutdownNow();
  }

  private final class Connection {
    private final String token;
    private final Integer headerTenantId;
    private final SseEmitter emitter;
    private final AtomicReference<String> pending = new AtomicReference<>();
    private final AtomicBoolean writing = new AtomicBoolean();
    private final AtomicBoolean closed = new AtomicBoolean();
    private String previous;
    private long sentAt;

    private Connection(String token, Integer headerTenantId, SseEmitter emitter) {
      this.token = token;
      this.headerTenantId = headerTenantId;
      this.emitter = emitter;
    }

    private void offer(String current) {
      if (closed.get()) return;
      pending.set(current);
      drain();
    }

    private void drain() {
      if (closed.get() || !writing.compareAndSet(false, true)) return;
      try { writers.execute(this::write); }
      catch (java.util.concurrent.RejectedExecutionException error) { writing.set(false); close(); }
    }

    private void write() {
      try {
        String current;
        while (!closed.get() && (current = pending.getAndSet(null)) != null) {
          validate(token, headerTenantId);
          if (closed.get()) return;
          if (!current.equals(previous)) {
            emitter.send(SseEmitter.event().name(previous == null ? "snapshot" : "patch").data(current));
            previous = current;
            sentAt = clock.millis();
          } else if (clock.millis() - sentAt >= 15000) {
            emitter.send(SseEmitter.event().comment("heartbeat"));
            sentAt = clock.millis();
          }
        }
      } catch (IOException error) {
        remove();
      } catch (ApiException error) {
        close();
      } catch (Exception error) {
        log.error("Worker stream write failed", error);
        close();
      } finally {
        writing.set(false);
        if (!closed.get() && pending.get() != null) drain();
      }
    }

    private void remove() { closed.set(true); pending.set(null); connections.remove(this); }
    private void close() { if (closed.compareAndSet(false, true)) { pending.set(null); connections.remove(this); emitter.complete(); } }
  }
}
