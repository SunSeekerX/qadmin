# 国际化资源服务（前端 i18n 拉取用）。复用 I18nCatalog 的 catalog 数据
# 端点对齐 NestJS I18nController（langs / catalog/:lang / t）
class I18nService
  class << self
    # 支持的语言列表
    def supported_langs
      I18nCatalog::CATALOGS.keys
    end

    # 某语言的完整文案包，缺失回退默认语言再回退兜底
    def catalog(lang)
      I18nCatalog::CATALOGS[lang] ||
        I18nCatalog::CATALOGS[Env.i18n_default_lang] ||
        I18nCatalog::CATALOGS[I18nCatalog::DEFAULT_LANG]
    end

    # 翻译单个 key（按请求语言）
    def translate(key, lang)
      I18nCatalog.t(key, lang: lang)
    end
  end
end
