package com.qadmin.common

// 雪花 ID（对齐 NestJS utils.ts）：twepoch=1659151940881，41 时间戳 + 5 数据中心 + 5 机器 + 12 序列。
// 默认 worker=1 / dataCenter=1，与三端同一 ID 空间。时钟回拨抛错。
object Snowflake {
    private const val TWEPOCH = 1659151940881L
    private const val WORKER_ID = 1L
    private const val DATA_CENTER_ID = 1L

    private const val WORKER_BITS = 5
    private const val DC_BITS = 5
    private const val SEQ_BITS = 12
    private const val MAX_SEQ = -1L shl SEQ_BITS xor -1L          // 4095
    private const val WORKER_SHIFT = SEQ_BITS                      // 12
    private const val DC_SHIFT = SEQ_BITS + WORKER_BITS           // 17
    private const val TS_SHIFT = SEQ_BITS + WORKER_BITS + DC_BITS // 22

    private var sequence = 0L
    private var lastTimestamp = -1L

    @Synchronized
    fun nextId(): Long {
        var now = System.currentTimeMillis()
        if (now < lastTimestamp) throw IllegalStateException("时钟回拨，拒绝生成 ID")
        if (now == lastTimestamp) {
            sequence = (sequence + 1) and MAX_SEQ
            if (sequence == 0L) {
                while (now <= lastTimestamp) now = System.currentTimeMillis()
            }
        } else {
            sequence = 0L
        }
        lastTimestamp = now
        return ((now - TWEPOCH) shl TS_SHIFT) or (DATA_CENTER_ID shl DC_SHIFT) or (WORKER_ID shl WORKER_SHIFT) or sequence
    }

    fun genId(): String = nextId().toString()
}
