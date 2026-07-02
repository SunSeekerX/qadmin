package com.qadmin.modules.infra.apilog

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import java.time.LocalDateTime

// API 访问日志（日志表，仅 create_time，不继承 BaseEntity）。createTime 写入处手设 UTC。
// 列名全为下划线风格，与表结构逐字对齐，无 camelCase 列。
@TableName("api_access_log")
class ApiAccessLogEntity {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var userId: Int? = 0
    var requestMethod: String? = ""
    var requestUrl: String? = ""
    var requestParams: String? = null
    var userIp: String? = ""
    var userAgent: String? = ""
    var status: Int? = 0
    var resultCode: Int? = 0
    var resultMsg: String? = ""
    var duration: Int? = 0
    var createTime: LocalDateTime? = null
}
