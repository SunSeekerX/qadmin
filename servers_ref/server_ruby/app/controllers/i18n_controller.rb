# 国际化控制器（薄壳）。全部公开。端点对齐 NestJS I18nController
class I18nController < ApplicationController
  # GET system/i18n/langs —— 支持的语言列表
  def langs
    render_data(I18nService.supported_langs)
  end

  # GET system/i18n/catalog/:lang —— 某语言完整文案包
  def catalog
    render_data(I18nService.catalog(params[:lang]))
  end

  # GET system/i18n/t —— 翻译指定 key（按 Accept-Language）
  def translate
    render_data(I18nService.translate(params[:key], req_lang))
  end
end
