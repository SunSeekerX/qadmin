# 敏感词控制器（薄壳）。端点/权限串逐字对齐 NestJS SensitiveWordController
# Controller 'system/sensitive-word'：CRUD（需权限）+ 文本检测 test（仅需登录）
class SensitiveWordController < ApplicationController
  before_action :authenticate!

  # GET system/sensitive-word/list —— 分页查询敏感词
  def list
    require_permissions!('system:sensitive-word:query')
    offset, limit = pagination
    rows, total = SensitiveWordService.list(word: params[:word], status: params[:status], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # POST system/sensitive-word/test —— 检测文本是否含敏感词（仅需登录）
  def test
    text = params[:text].to_s
    words = SensitiveWordService.validate(text)
    render_data({ valid: words.empty?, words: words, replaced: SensitiveWordService.replace(text) })
  end

  # GET system/sensitive-word/:id —— 敏感词详情
  def show
    require_permissions!('system:sensitive-word:query')
    render_data(SensitiveWordService.find_by_id(params[:id]))
  end

  # POST system/sensitive-word —— 新增敏感词
  def create
    require_permissions!('system:sensitive-word:add')
    validate! do |v|
      v.object_body!
      v.required(:word); v.string(:word); v.length(:word, max: 64)
    end
    SensitiveWordService.add(word_params)
    render_ok
  end

  # PUT system/sensitive-word —— 编辑敏感词
  def update
    require_permissions!('system:sensitive-word:edit')
    validate! do |v|
      v.object_body!
      v.string(:word); v.length(:word, max: 64)
    end
    SensitiveWordService.update(word_params)
    render_ok
  end

  # DELETE system/sensitive-word/:ids —— 删除敏感词（逗号分隔）
  def destroy
    require_permissions!('system:sensitive-word:remove')
    SensitiveWordService.delete(params[:ids].to_s.split(','))
    render_ok
  end

  private

  def word_params
    params.permit(:id, :word, :status, :remark).to_h
  end
end
