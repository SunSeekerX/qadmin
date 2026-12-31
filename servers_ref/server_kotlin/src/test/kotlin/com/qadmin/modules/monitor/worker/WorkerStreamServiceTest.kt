package com.qadmin.modules.monitor.worker

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.ApiException
import com.qadmin.common.LoginUser
import com.qadmin.common.Keep
import com.qadmin.common.RequiresPermissions
import com.qadmin.common.UserContext
import com.qadmin.security.AuthValidator
import com.qadmin.security.PermissionAspect
import com.qadmin.security.JwtService
import com.qadmin.shared.WorkerRegistry
import com.qadmin.shared.RedisKeys
import com.auth0.jwt.interfaces.Claim
import com.auth0.jwt.interfaces.DecodedJWT
import org.awaitility.Awaitility
import org.junit.jupiter.api.AfterEach
import org.junit.jupiter.api.Assertions.*
import org.junit.jupiter.api.Test
import org.mockito.Mockito.*
import org.mockito.Answers
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.jdbc.core.JdbcTemplate
import org.springframework.jdbc.core.RowMapper
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter
import org.springframework.test.web.servlet.setup.MockMvcBuilders
import org.springframework.test.web.servlet.request.MockMvcRequestBuilders
import org.springframework.test.web.servlet.result.MockMvcResultMatchers
import java.io.IOException
import java.time.Clock
import java.time.Duration
import java.time.Instant
import java.time.ZoneId
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.function.Consumer
import java.sql.ResultSet

class WorkerStreamServiceTest {
    private val registry = mock(WorkerRegistry::class.java)
    private val auth = mock(AuthValidator::class.java)
    private val permissions = mock(PermissionAspect::class.java)
    private val clock = MutableClock()
    private val service = WorkerStreamService(registry, auth, permissions, ObjectMapper(), clock)

    init {
        `when`(auth.validate(anyString())).thenReturn(LoginUser(2, 0, "session", "token"))
        `when`(registry.getAllWorkerMetrics()).thenReturn(cluster(1))
    }

    @AfterEach fun stop() { service.stop() }

    @Test fun mvcRouteStreamsUnwrappedClusterAndDeclaresResourcePermission() {
        val endpoint = WorkerStreamController::class.java.getMethod("workerStream", jakarta.servlet.http.HttpServletResponse::class.java)
        assertArrayEquals(arrayOf("monitor:resource:list"), endpoint.getAnnotation(RequiresPermissions::class.java).value)
        assertNotNull(endpoint.getAnnotation(Keep::class.java))
        UserContext.set(LoginUser(2, 0, "session", "fixture"))
        try {
            val mvc = MockMvcBuilders.standaloneSetup(WorkerStreamController(service)).build()
            val result = mvc.perform(MockMvcRequestBuilders.get("/monitor/dashboard/worker-stream"))
                .andExpect(MockMvcResultMatchers.request().asyncStarted())
                .andExpect(MockMvcResultMatchers.header().string("Cache-Control", "no-cache, no-transform"))
                .andReturn()
            Awaitility.await().atMost(Duration.ofSeconds(3)).untilAsserted {
                val body = result.response.contentAsString
                assertTrue(body.contains("event:snapshot"))
                assertTrue(body.contains("data:{\"cluster\":"))
                assertFalse(body.contains("\"code\":"))
            }
        } finally { UserContext.clear() }
    }

    @Test fun sharedSamplingSnapshotPatchAndHeartbeat() {
        val first = RecordingEmitter(); val second = RecordingEmitter()
        service.open("first", first); service.open("second", second)
        first.awaitFrames(1); second.awaitFrames(1)
        verify(registry, times(1)).getAllWorkerMetrics()
        assertTrue(first.frames[0].contains("event:snapshot"))
        assertFalse(first.frames[0].contains("secret"))
        clearInvocations(auth)
        clock.advance(5000); service.publish()
        verify(auth, timeout(3000).times(2)).validate(anyString())
        assertEquals(1, first.frames.size); assertEquals(1, second.frames.size)
        clock.advance(10000); service.publish()
        first.awaitFrames(2); second.awaitFrames(2)
        assertEquals(":heartbeat\n\n", first.frames[1])
        `when`(registry.getAllWorkerMetrics()).thenReturn(cluster(2))
        clock.advance(5000); service.publish()
        first.awaitFrames(3); second.awaitFrames(3)
        assertTrue(first.frames[2].contains("event:patch"))
        assertTrue(first.frames[2].contains("\"count\":2"))
        verify(registry, times(4)).getAllWorkerMetrics()
    }

    @Test fun missingResourcePermissionIsRejectedBeforeSampling() {
        doThrow(ApiException("forbidden", 403)).`when`(permissions).requirePermission(2, "monitor:resource:list")
        assertThrows(ApiException::class.java) { service.open("dashboard-only", RecordingEmitter()) }
        verifyNoInteractions(registry)
    }

    @Test fun realValidatorClosesExpiredAndDisabledTenantStreams() {
        val jwt = mock(JwtService::class.java)
        val decoded = mock(DecodedJWT::class.java)
        val userClaim = mock(Claim::class.java); val tenantClaim = mock(Claim::class.java)
        val versionClaim = mock(Claim::class.java); val sessionClaim = mock(Claim::class.java)
        `when`(jwt.verify("tenant-token")).thenReturn(decoded)
        `when`(decoded.getClaim("userId")).thenReturn(userClaim); `when`(userClaim.asInt()).thenReturn(2)
        `when`(decoded.getClaim("tenantId")).thenReturn(tenantClaim); `when`(tenantClaim.asInt()).thenReturn(7)
        `when`(decoded.getClaim("pv")).thenReturn(versionClaim); `when`(versionClaim.asInt()).thenReturn(1)
        `when`(decoded.getClaim("sid")).thenReturn(sessionClaim); `when`(sessionClaim.asString()).thenReturn("session")
        val idleClaim = mock(Claim::class.java)
        `when`(decoded.getClaim("idle")).thenReturn(idleClaim)
        `when`(idleClaim.asLong()).thenReturn(600L)
        val maxExpireAt = System.currentTimeMillis() + 3_600_000
        `when`(decoded.expiresAt).thenReturn(java.util.Date(maxExpireAt))
        val idleExpireAt = System.currentTimeMillis() + 600_000
        val revoked = AtomicBoolean(false)
        val redis = mock(StringRedisTemplate::class.java) { invocation ->
            if (invocation.method.name != "execute") Answers.RETURNS_DEFAULTS.answer(invocation)
            else {
                val keys = invocation.arguments[1] as List<*>
                assertEquals(RedisKeys.adminSessionToken(2, "session"), keys[1])
                assertEquals(RedisKeys.adminOnlineSession(2, "session"), keys[3])
                if (revoked.get()) 0L else idleExpireAt
            }
        }
        val expired = AtomicBoolean(false); val disabled = AtomicBoolean(false)
        val jdbc = mock(JdbcTemplate::class.java) { invocation ->
            if (invocation.method.name != "query") Answers.RETURNS_DEFAULTS.answer(invocation)
            else {
                val result = mock(ResultSet::class.java)
                val tenantQuery = (invocation.arguments[0] as String).contains("FROM sys_tenant")
                `when`(result.getString("user_name")).thenReturn("fixture")
                `when`(result.getString("name")).thenReturn("fixture tenant")
                `when`(result.getString("status")).thenReturn(if (tenantQuery && disabled.get()) "1" else "0")
                `when`(result.getString("del_flag")).thenReturn("0")
                `when`(result.getInt("tenant_id")).thenReturn(7)
                `when`(result.getBoolean("expired")).thenReturn(expired.get())
                @Suppress("UNCHECKED_CAST") val rowMapper = invocation.arguments[1] as RowMapper<Any>
                listOf(rowMapper.mapRow(result, 0))
            }
        }
        val validator = AuthValidator(jwt, redis, jdbc)
        val active = validator.validate("tenant-token")
        assertEquals(idleExpireAt, active.idleExpireAt)
        assertEquals(maxExpireAt, active.maxExpireAt)
        revoked.set(true)
        assertThrows(ApiException::class.java) { validator.validate("tenant-token") }
        revoked.set(false)
        val tenantService = WorkerStreamService(registry, validator, permissions, ObjectMapper(), clock)
        try {
            val first = RecordingEmitter()
            tenantService.open("tenant-token", first); first.awaitFrames(1)
            expired.set(true); tenantService.publish()
            assertTrue(first.closed.await(3, TimeUnit.SECONDS)); assertEquals(1, first.frames.size)
            assertThrows(ApiException::class.java) { tenantService.open("tenant-token", RecordingEmitter()) }
            expired.set(false)
            val second = RecordingEmitter()
            tenantService.open("tenant-token", second); second.awaitFrames(1)
            disabled.set(true); tenantService.publish()
            assertTrue(second.closed.await(3, TimeUnit.SECONDS)); assertEquals(1, second.frames.size)
        } finally { tenantService.stop() }
    }

    @Test fun permissionLossAndSessionExpiryCloseWithoutData() {
        val emitter = RecordingEmitter()
        service.open("first", emitter); emitter.awaitFrames(1)
        doThrow(ApiException("forbidden", 403)).`when`(permissions).requirePermission(2, "monitor:resource:list")
        service.publish()
        assertTrue(emitter.closed.await(3, TimeUnit.SECONDS)); assertEquals(1, emitter.frames.size)
        reset(permissions)
        val expired = RecordingEmitter()
        service.open("expires", expired); expired.awaitFrames(1)
        `when`(auth.validate("expires")).thenThrow(ApiException("expired", 401))
        service.publish()
        assertTrue(expired.closed.await(3, TimeUnit.SECONDS)); assertEquals(1, expired.frames.size)
        clearInvocations(registry)
        clock.advance(5000); service.publish()
        verifyNoInteractions(registry)
    }

    @Test fun disconnectAndShutdownReleaseSubscriptions() {
        val disconnected = RecordingEmitter()
        service.open("disconnected", disconnected); disconnected.awaitFrames(1)
        disconnected.error.accept(IOException("closed"))
        clearInvocations(registry)
        clock.advance(5000); service.publish()
        verifyNoInteractions(registry)
        val remaining = RecordingEmitter()
        service.open("remaining", remaining); remaining.awaitFrames(1)
        service.stop()
        assertTrue(remaining.closed.await(3, TimeUnit.SECONDS))
    }

    @Test fun slowClientDoesNotBlockOthersAndOnlyKeepsLatestPendingFrame() {
        val slow = RecordingEmitter().apply { release = CountDownLatch(1) }
        service.open("slow", slow)
        assertTrue(slow.entered.await(3, TimeUnit.SECONDS))
        val healthy = RecordingEmitter()
        service.open("healthy", healthy); healthy.awaitFrames(1)
        for (count in 2..4) {
            `when`(registry.getAllWorkerMetrics()).thenReturn(cluster(count))
            clock.advance(5000); service.publish(); healthy.awaitFrames(count)
        }
        slow.release!!.countDown(); slow.awaitFrames(2)
        assertTrue(slow.frames[1].contains("\"count\":4"))
    }

    private fun cluster(count: Int): Map<String, Any?> = mapOf(
        "workers" to listOf(mapOf("id" to "kotlin_test")), "metrics" to mapOf("count" to count),
        "slots" to emptyMap<String, Any>(), "secret" to "must not leak",
    )

    private class MutableClock : Clock() {
        @Volatile private var time = 100000L
        fun advance(millis: Long) { time += millis }
        override fun millis(): Long = time
        override fun instant(): Instant = Instant.ofEpochMilli(time)
        override fun getZone(): ZoneId = ZoneId.of("UTC")
        override fun withZone(zone: ZoneId): Clock = this
    }

    private class RecordingEmitter : SseEmitter() {
        val frames = CopyOnWriteArrayList<String>()
        val entered = CountDownLatch(1)
        val closed = CountDownLatch(1)
        var release: CountDownLatch? = null
        lateinit var error: Consumer<Throwable>
        override fun send(builder: SseEventBuilder) {
            entered.countDown()
            release?.let { check(it.await(3, TimeUnit.SECONDS)) }
            frames.add(builder.build().joinToString("") { it.data.toString() })
        }
        override fun onError(callback: Consumer<Throwable>) { error = callback }
        override fun complete() { closed.countDown() }
        fun awaitFrames(count: Int) { Awaitility.await().atMost(Duration.ofSeconds(3)).untilAsserted { assertEquals(count, frames.size) } }
    }
}
