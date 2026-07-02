require 'active_record'

# AR 仅作查询层：映射表名 + 列，禁 association/关系映射，表间关联程序代码做
# 关闭 STI、时间戳由代码显式控制
class ApplicationRecord < ActiveRecord::Base
  self.abstract_class = true

  # 公共字符串列（remark/create_by/update_by）在 init.sql 为 NOT NULL DEFAULT ''，
  # 省略时 AR 会写 NULL 触发约束错误。写入前把这些列的 nil 归一为 ''（对齐 NestJS @Column default:''）。
  BLANK_DEFAULT_COLUMNS = %w[remark create_by update_by].freeze

  before_save :default_blank_base_columns

  private

  def default_blank_base_columns
    BLANK_DEFAULT_COLUMNS.each do |col|
      next unless has_attribute?(col)
      self[col] = '' if self[col].nil?
    end
  end
end
