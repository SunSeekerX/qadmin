package com.qadmin.modules.monitor.worker

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.ApiException
import com.qadmin.security.AuthValidator
import com.qadmin.security.PermissionAspect
import com.qadmin.shared.WorkerRegistry
import jakarta.annotation.PreDestroy
import org.slf4j.LoggerFactory
import org.springframework.beans.factory.annotation.Autowired
import org.springframework.scheduling.annotation.Scheduled
import org.springframework.stereotype.Service
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter
import java.io.IOException
import java.time.Clock
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference

@Service
class WorkerStreamService internal constructor(
    private val registry: WorkerRegistry,
    private val auth: AuthValidator,
    private val permissions: PermissionAspect,
    private val mapper: ObjectMapper,
    private val clock: Clock,
) {
    @Autowired
    constructor(registry: WorkerRegistry, auth: AuthValidator, permissions: PermissionAspect, mapper: ObjectMapper) :
        this(registry, auth, permissions, mapper, Clock.systemUTC())

    private val log = LoggerFactory.getLogger(javaClass)
    private val writers = Executors.newVirtualThreadPerTaskExecutor()
    private val connections = ConcurrentHashMap.newKeySet<Connection>()
    @Volatile private var stopped = false
    private var sampledAt = 0L
    private var cached: String? = null

    fun open(token: String): SseEmitter = open(token, SseEmitter(0L))

    @Synchronized
    internal fun open(token: String, emitter: SseEmitter): SseEmitter {
        validate(token)
        check(!stopped) { "Worker stream is stopping" }
        val connection = Connection(token, emitter)
        emitter.onCompletion(connection::remove)
        emitter.onTimeout(connection::close)
        emitter.onError { connection.remove() }
        connections.add(connection)
        try {
            if (stopped) connection.close() else connection.offer(snapshot())
        } catch (error: Exception) {
            connection.close()
            throw IllegalStateException("Worker snapshot failed", error)
        }
        return emitter
    }

    private fun validate(token: String) {
        val user = auth.validate(token)
        permissions.requirePermission(user.userId, "monitor:resource:list")
    }

    @Synchronized
    private fun snapshot(): String {
        if (cached == null || clock.millis() - sampledAt >= 5000) {
            val cluster = registry.getAllWorkerMetrics()
            cached = mapper.writeValueAsString(mapOf("cluster" to mapOf(
                "workers" to cluster["workers"], "metrics" to cluster["metrics"], "slots" to cluster["slots"],
            )))
            sampledAt = clock.millis()
        }
        return cached!!
    }

    @Scheduled(fixedDelay = 5000)
    @Synchronized
    fun publish() {
        if (stopped || connections.isEmpty()) return
        try {
            val current = snapshot()
            connections.forEach { it.offer(current) }
        } catch (error: Exception) {
            log.error("Worker stream sampling failed", error)
            connections.forEach { it.close() }
        }
    }

    @PreDestroy
    fun stop() {
        stopped = true
        connections.forEach { it.close() }
        writers.shutdownNow()
    }

    private inner class Connection(private val token: String, private val emitter: SseEmitter) {
        private val pending = AtomicReference<String?>()
        private val writing = AtomicBoolean()
        private val closed = AtomicBoolean()
        private var previous: String? = null
        private var sentAt = 0L

        fun offer(current: String) {
            if (closed.get()) return
            pending.set(current)
            drain()
        }

        private fun drain() {
            if (closed.get() || !writing.compareAndSet(false, true)) return
            try { writers.execute(::write) }
            catch (error: RejectedExecutionException) { writing.set(false); close() }
        }

        private fun write() {
            try {
                while (!closed.get()) {
                    val current = pending.getAndSet(null) ?: break
                    validate(token)
                    if (closed.get()) return
                    if (current != previous) {
                        emitter.send(SseEmitter.event().name(if (previous == null) "snapshot" else "patch").data(current))
                        previous = current
                        sentAt = clock.millis()
                    } else if (clock.millis() - sentAt >= 15000) {
                        emitter.send(SseEmitter.event().comment("heartbeat"))
                        sentAt = clock.millis()
                    }
                }
            } catch (error: IOException) {
                remove()
            } catch (error: ApiException) {
                close()
            } catch (error: Exception) {
                log.error("Worker stream write failed", error)
                close()
            } finally {
                writing.set(false)
                if (!closed.get() && pending.get() != null) drain()
            }
        }

        fun remove() { closed.set(true); pending.set(null); connections.remove(this) }
        fun close() {
            if (closed.compareAndSet(false, true)) {
                pending.set(null)
                connections.remove(this)
                emitter.complete()
            }
        }
    }
}
