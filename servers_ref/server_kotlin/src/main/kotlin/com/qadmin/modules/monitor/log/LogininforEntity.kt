package com.qadmin.modules.monitor.log

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import java.time.LocalDateTime

// 登录日志（日志表从简）。status: 0成功 1失败。
@TableName("mon_logininfor")
class LogininforEntity {
    @TableId(value = "info_id", type = IdType.AUTO)
    var infoId: Int? = null
    var userName: String? = ""
    var ipaddr: String? = ""
    var loginLocation: String? = ""
    var browser: String? = ""
    var os: String? = ""
    var status: String? = "0"
    var msg: String? = ""
    var loginTime: LocalDateTime? = null
}
