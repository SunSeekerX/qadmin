package com.qadmin.modules.system.sensitiveword

import com.qadmin.common.PageQuery

// 敏感词分页查询参数（对齐 NestJS ReqSensitiveWordListDto：word like / status eq）
class SensitiveWordListDto : PageQuery() {
    var word: String? = null
    var status: String? = null
}

// 文本检测入参（对齐 NestJS ReqSensitiveTestDto）
class SensitiveTestDto {
    var text: String? = null
}
