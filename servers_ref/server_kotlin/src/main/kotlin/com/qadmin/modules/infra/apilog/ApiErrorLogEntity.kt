package com.qadmin.modules.infra.apilog

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import java.time.LocalDateTime

// API 错误日志（日志表，仅 create_time，不继承 BaseEntity）。记录服务端(>=500)异常堆栈。
// processStatus: 0未处理 1已处理 2已忽略。createTime 写入处手设 UTC。
@TableName("api_error_log")
class ApiErrorLogEntity {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var userId: Int? = 0
    var requestMethod: String? = ""
    var requestUrl: String? = ""
    var requestParams: String? = null
    var userIp: String? = ""
    var userAgent: String? = ""
    var exceptionName: String? = ""
    var exceptionMessage: String? = null
    var exceptionStackTrace: String? = null
    var processStatus: String? = "0"
    var createTime: LocalDateTime? = null
}
