package com.qadmin.modules.system.i18n

import com.qadmin.common.DataObj
import com.qadmin.common.Public
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.RequestHeader
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// 国际化控制器（对标 NestJS I18nController）。无表，文案由 I18nCatalog 常量承载。
// 全部公开（前端未登录即可拉语言包）。前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。
@RestController
@RequestMapping("/system/i18n")
class I18nController {

    // 支持的语言列表
    @Public
    @GetMapping("/langs")
    fun langs(): Any? = DataObj.create(I18nCatalog.supportedLangs())

    // 某语言的完整文案包，前端 i18n 拉取
    @Public
    @GetMapping("/catalog/{lang}")
    fun catalog(@PathVariable lang: String): Any? = DataObj.create(I18nCatalog.getCatalog(lang))

    // 翻译单个 key（按 Accept-Language 选语言）
    @Public
    @GetMapping("/t")
    fun translate(
        @RequestParam key: String,
        @RequestHeader(name = "Accept-Language", required = false) acceptLanguage: String?,
    ): Any? = DataObj.create(I18nCatalog.translate(key, I18nCatalog.parseLang(acceptLanguage)))
}
