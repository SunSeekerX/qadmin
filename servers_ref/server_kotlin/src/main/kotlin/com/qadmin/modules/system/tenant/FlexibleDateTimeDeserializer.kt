package com.qadmin.modules.system.tenant

import com.fasterxml.jackson.core.JsonParser
import com.fasterxml.jackson.databind.DeserializationContext
import com.fasterxml.jackson.databind.JsonDeserializer
import java.time.LocalDate
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter

// 宽松日期时间反序列化器：前端过期时间用 el-date-picker(type=date, value-format=YYYY-MM-DD) 提交，
// 形如 "2026-06-14"，无法被默认 ISO_LOCAL_DATE_TIME 解析。这里兼容 日期/日期时间/ISO 三种入参。
// 仅作用于 TenantEntity.expireTime（系统边界做防御性解析，对齐通用规范）。
class FlexibleDateTimeDeserializer : JsonDeserializer<LocalDateTime>() {

    override fun deserialize(parser: JsonParser, ctxt: DeserializationContext): LocalDateTime? {
        val text = parser.valueAsString?.trim()
        if (text.isNullOrEmpty()) return null
        // 纯日期 → 当天 00:00:00
        if (DATE.matches(text)) return LocalDate.parse(text).atStartOfDay()
        // 日期时间 "yyyy-MM-dd HH:mm:ss"
        if (DATE_TIME.matches(text)) return LocalDateTime.parse(text, DATE_TIME_FMT)
        // 其余按 ISO 解析（如 "2026-06-14T00:00:00"）
        return LocalDateTime.parse(text)
    }

    companion object {
        private val DATE = Regex("^\\d{4}-\\d{2}-\\d{2}$")
        private val DATE_TIME = Regex("^\\d{4}-\\d{2}-\\d{2} \\d{2}:\\d{2}:\\d{2}$")
        private val DATE_TIME_FMT = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss")
    }
}
