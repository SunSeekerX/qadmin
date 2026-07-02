package com.qadmin.modules.infra.file

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 文件记录（对标 NestJS FileRecord、芋道 infra_file）。表名 file 是 MySQL 保留字，必须反引号。
// 程序关联 config_id（无外键）。物理删除。
@TableName("`file`")
class FileRecordEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    @TableField("config_id")
    var configId: Int? = 0
    var name: String? = ""
    var path: String? = ""
    var url: String? = ""
    var type: String? = ""
    var size: Int? = 0
}
