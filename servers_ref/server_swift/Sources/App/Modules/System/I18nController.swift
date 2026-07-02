import Vapor

// 国际化控制器（system/i18n，公开）。逐字对齐 NestJS sys_i18n.controller.ts。
// 前端 i18n 拉取语言列表/文案包；t 翻译单 key（按 Accept-Language）。注册在未鉴权路由组。
struct I18nController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "i18n")

        group.get("langs", use: langs)
        group.get("catalog", ":lang", use: catalog)
        group.get("t", use: translate)
    }

    // 支持的语言列表
    func langs(_ req: Request) async throws -> DataResponse<[String]> {
        DataResponse(I18nCatalog.catalogs.keys.sorted())
    }

    // 某语言完整文案包
    func catalog(_ req: Request) async throws -> CatalogResponse {
        let lang = req.parameters.get("lang") ?? I18nCatalog.defaultLang
        let table = I18nCatalog.catalogs[lang] ?? I18nCatalog.catalogs[I18nCatalog.defaultLang] ?? [:]
        return CatalogResponse(data: table)
    }

    // 翻译单个 key（按 Accept-Language）
    func translate(_ req: Request) async throws -> ScalarStringResponse {
        let key = req.query[String.self, at: "key"] ?? ""
        return ScalarStringResponse(I18nCatalog.translate(key, lang: req.requestLang))
    }
}

// 文案包响应（data 为动态 key 字典，作 Codable 属性挂载，不走 DataResponse 泛型）
struct CatalogResponse: Content {
    var code = 200
    var msg = "Ok"
    var data: [String: String]
}
