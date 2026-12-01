package com.qadmin.modules.monitor;

import static org.junit.jupiter.api.Assertions.*;
import static org.mockito.Mockito.*;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.ApiException;
import com.qadmin.common.AuthInterceptor;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.LoginUser;
import com.qadmin.common.Keep;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.system.tenant.TenantService;
import com.qadmin.modules.system.tenant.entity.Tenant;
import com.qadmin.modules.system.tenant.mapper.TenantMapper;
import java.io.IOException;
import java.time.Clock;
import java.time.Duration;
import java.time.Instant;
import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.time.ZoneId;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;
import org.awaitility.Awaitility;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.Test;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;
import org.springframework.test.web.servlet.setup.MockMvcBuilders;
import org.springframework.test.web.servlet.request.MockMvcRequestBuilders;
import org.springframework.test.web.servlet.result.MockMvcResultMatchers;

class WorkerStreamServiceTest {
  private final WorkerSnapshotService snapshots = mock(WorkerSnapshotService.class);
  private final AuthInterceptor auth = mock(AuthInterceptor.class);
  private final MutableClock clock = new MutableClock();
  private final TenantMapper tenantMapper = mock(TenantMapper.class);
  private final TenantService tenants = new TenantService(tenantMapper, null, null, null, null, null);
  private final AppProperties properties = new AppProperties();
  private final WorkerStreamService service = new WorkerStreamService(snapshots, auth, new ObjectMapper(), tenants, properties, clock);
  private final LoginUser user = new LoginUser();

  WorkerStreamServiceTest() {
    user.setUserId(2);
    user.setPermissions(Set.of("monitor:resource:list"));
    when(auth.authenticate(anyString())).thenReturn(user);
    when(snapshots.getAllWorkerMetrics()).thenReturn(cluster(1));
  }

  @AfterEach void stop() { service.stop(); }

  @Test void mvcRouteStreamsAnUnwrappedClusterAndDeclaresResourcePermission() throws Exception {
    var endpoint = WorkerStreamController.class.getMethod("workerStream", jakarta.servlet.http.HttpServletResponse.class);
    assertArrayEquals(new String[] { "monitor:resource:list" }, endpoint.getAnnotation(RequiresPermissions.class).value());
    assertNotNull(endpoint.getAnnotation(Keep.class));
    user.setToken("fixture");
    AuthHolder.set(user);
    try {
      var mvc = MockMvcBuilders.standaloneSetup(new WorkerStreamController(service)).build();
      var result = mvc.perform(MockMvcRequestBuilders.get("/monitor/dashboard/worker-stream"))
          .andExpect(MockMvcResultMatchers.request().asyncStarted())
          .andExpect(MockMvcResultMatchers.header().string("Cache-Control", "no-cache, no-transform"))
          .andReturn();
      Awaitility.await().atMost(Duration.ofSeconds(3)).untilAsserted(() -> {
        String body = result.getResponse().getContentAsString();
        assertTrue(body.contains("event:snapshot"));
        assertTrue(body.contains("data:{\"cluster\":"));
        assertFalse(body.contains("\"code\":"));
      });
    } finally { AuthHolder.clear(); }
  }

  @Test void sharesSamplingAndSendsSnapshotPatchAndHeartbeatOnly() throws Exception {
    RecordingEmitter first = new RecordingEmitter(), second = new RecordingEmitter();
    service.open("first", first);
    service.open("second", second);
    first.awaitFrames(1); second.awaitFrames(1);
    verify(snapshots, times(1)).getAllWorkerMetrics();
    assertTrue(first.frames.getFirst().contains("event:snapshot"));
    assertTrue(first.frames.getFirst().contains("\"cluster\""));
    assertFalse(first.frames.getFirst().contains("secret"));
    clearInvocations(auth);
    clock.advance(5000); service.publish();
    verify(auth, timeout(3000).times(2)).authenticate(anyString());
    assertEquals(1, first.frames.size()); assertEquals(1, second.frames.size());
    clock.advance(10000);
    service.publish();
    first.awaitFrames(2); second.awaitFrames(2);
    assertEquals(":heartbeat\n\n", first.frames.get(1));
    when(snapshots.getAllWorkerMetrics()).thenReturn(cluster(2));
    clock.advance(5000);
    service.publish();
    first.awaitFrames(3); second.awaitFrames(3);
    assertTrue(first.frames.get(2).contains("event:patch"));
    assertTrue(first.frames.get(2).contains("\"count\":2"));
    verify(snapshots, times(4)).getAllWorkerMetrics();
  }

  @Test void missingResourcePermissionIsRejectedBeforeSampling() {
    user.setPermissions(Set.of("monitor:dashboard:query"));
    assertThrows(ApiException.class, () -> service.open("dashboard-only", new RecordingEmitter()));
    verifyNoInteractions(snapshots);
  }

  @Test void expiredAndDisabledTenantStopsExistingStreamsAndRejectsNewConnections() throws Exception {
    properties.setTenantEnable(true);
    user.setTenantId(7);
    Tenant tenant = new Tenant();
    tenant.setTenantId(7); tenant.setName("fixture"); tenant.setStatus("0");
    tenant.setExpireTime(LocalDateTime.now(ZoneOffset.UTC).plusDays(1));
    when(tenantMapper.selectById(7)).thenReturn(tenant);
    RecordingEmitter expired = new RecordingEmitter();
    service.open("tenant", expired); expired.awaitFrames(1);
    tenant.setExpireTime(LocalDateTime.now(ZoneOffset.UTC).minusMinutes(1));
    service.publish();
    assertTrue(expired.closed.await(3, TimeUnit.SECONDS)); assertEquals(1, expired.frames.size());
    assertThrows(ApiException.class, () -> service.open("expired", new RecordingEmitter()));

    tenant.setExpireTime(LocalDateTime.now(ZoneOffset.UTC).plusDays(1));
    RecordingEmitter disabled = new RecordingEmitter();
    service.open("tenant", disabled); disabled.awaitFrames(1);
    tenant.setStatus("1"); service.publish();
    assertTrue(disabled.closed.await(3, TimeUnit.SECONDS)); assertEquals(1, disabled.frames.size());
    assertThrows(ApiException.class, () -> service.open("disabled", new RecordingEmitter()));
  }

  @Test void platformHeaderTenantIsRevalidatedAndOrdinaryTenantCannotChangeTarget() throws Exception {
    properties.setTenantEnable(true);
    user.setTenantId(0);
    Tenant tenant = new Tenant(); tenant.setTenantId(7); tenant.setName("fixture"); tenant.setStatus("0");
    when(tenantMapper.selectById(7)).thenReturn(tenant);
    RecordingEmitter delegated = new RecordingEmitter();
    service.open("platform", 7, delegated); delegated.awaitFrames(1);
    tenant.setStatus("1"); service.publish();
    assertTrue(delegated.closed.await(3, TimeUnit.SECONDS)); assertEquals(1, delegated.frames.size());
    user.setTenantId(8);
    assertThrows(ApiException.class, () -> service.open("tenant", 7, new RecordingEmitter()));
    properties.setTenantEnable(false);
    RecordingEmitter singleTenant = new RecordingEmitter();
    service.open("single-tenant", 7, singleTenant); singleTenant.awaitFrames(1);
  }

  @Test void permissionLossAndExpiredSessionCloseWithoutSendingMoreData() throws Exception {
    RecordingEmitter emitter = new RecordingEmitter();
    service.open("first", emitter); emitter.awaitFrames(1);
    user.setPermissions(Set.of());
    service.publish();
    assertTrue(emitter.closed.await(3, TimeUnit.SECONDS));
    assertEquals(1, emitter.frames.size());
    user.setPermissions(Set.of("monitor:resource:list"));
    RecordingEmitter expired = new RecordingEmitter();
    service.open("expires", expired); expired.awaitFrames(1);
    when(auth.authenticate("expires")).thenThrow(new ApiException("expired", 401));
    service.publish();
    assertTrue(expired.closed.await(3, TimeUnit.SECONDS));
    assertEquals(1, expired.frames.size());
    clearInvocations(snapshots);
    clock.advance(5000); service.publish();
    verifyNoInteractions(snapshots);
  }

  @Test void disconnectAndShutdownUnsubscribe() throws Exception {
    RecordingEmitter disconnected = new RecordingEmitter();
    service.open("disconnect", disconnected); disconnected.awaitFrames(1);
    disconnected.error.accept(new IOException("closed"));
    clearInvocations(snapshots);
    clock.advance(5000); service.publish();
    verifyNoInteractions(snapshots);
    RecordingEmitter remaining = new RecordingEmitter();
    service.open("remaining", remaining); remaining.awaitFrames(1);
    service.stop();
    assertTrue(remaining.closed.await(3, TimeUnit.SECONDS));
  }

  @Test void blockedClientDoesNotBlockOthersAndKeepsOnlyTheLatestPendingSnapshot() throws Exception {
    RecordingEmitter slow = new RecordingEmitter();
    slow.release = new CountDownLatch(1);
    service.open("slow", slow);
    assertTrue(slow.entered.await(3, TimeUnit.SECONDS));
    RecordingEmitter healthy = new RecordingEmitter();
    service.open("healthy", healthy); healthy.awaitFrames(1);
    for (int count = 2; count <= 4; count++) {
      when(snapshots.getAllWorkerMetrics()).thenReturn(cluster(count));
      clock.advance(5000); service.publish(); healthy.awaitFrames(count);
    }
    slow.release.countDown(); slow.awaitFrames(2);
    assertEquals(2, slow.frames.size());
    assertTrue(slow.frames.get(1).contains("\"count\":4"));
  }

  private Map<String, Object> cluster(int count) {
    return Map.of("workers", List.of(Map.of("id", "java_test")), "metrics", Map.of("count", count), "slots", Map.of(), "secret", "must not leak");
  }

  private static final class MutableClock extends Clock {
    private volatile long time = 100000;
    void advance(long millis) { time += millis; }
    @Override public long millis() { return time; }
    @Override public Instant instant() { return Instant.ofEpochMilli(time); }
    @Override public ZoneId getZone() { return ZoneId.of("UTC"); }
    @Override public Clock withZone(ZoneId zone) { return this; }
  }

  private static final class RecordingEmitter extends SseEmitter {
    final List<String> frames = new CopyOnWriteArrayList<>();
    final CountDownLatch entered = new CountDownLatch(1), closed = new CountDownLatch(1);
    CountDownLatch release;
    Consumer<Throwable> error;
    @Override public void send(SseEventBuilder builder) throws IOException {
      entered.countDown();
      if (release != null) try { if (!release.await(3, TimeUnit.SECONDS)) throw new IOException("blocked test writer"); }
      catch (InterruptedException failure) { Thread.currentThread().interrupt(); throw new IOException(failure); }
      StringBuilder frame = new StringBuilder();
      builder.build().forEach(part -> frame.append(part.getData()));
      frames.add(frame.toString());
    }
    @Override public void onError(Consumer<Throwable> callback) { error = callback; }
    @Override public void complete() { closed.countDown(); }
    void awaitFrames(int size) { Awaitility.await().atMost(Duration.ofSeconds(3)).untilAsserted(() -> assertEquals(size, frames.size())); }
  }
}
