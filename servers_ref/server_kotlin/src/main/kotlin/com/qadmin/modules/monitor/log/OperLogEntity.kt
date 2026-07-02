package com.qadmin.modules.monitor.log

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import java.time.LocalDateTime

// 操作日志（日志表从简，不继承 BaseEntity）。status 为 int(0正常 1异常)，errorMsg 列名 camelCase。
@TableName("mon_oper_log")
class OperLogEntity {
    @TableId(value = "oper_id", type = IdType.AUTO)
    var operId: Int? = null
    var title: String? = ""
    var businessType: String? = "0"
    var method: String? = ""
    var requestMethod: String? = ""
    var operatorType: String? = "0"
    var operName: String? = ""
    var deptName: String? = ""
    var operUrl: String? = ""
    var operIp: String? = ""
    var operLocation: String? = ""
    var operParam: String? = ""
    var jsonResult: String? = ""
    var status: Int? = 0

    @TableField("errorMsg")
    var errorMsg: String? = ""

    var operTime: LocalDateTime? = null
}
