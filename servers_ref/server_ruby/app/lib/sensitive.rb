# 数据脱敏助手，对齐 NestJS server/src/common/sensitive.ts
# 出参打码：把密钥/密码等敏感列整体替换为 ******（@Sensitive(password) 语义）
# isMaskedOrEmpty：编辑回传打码值(纯 * 串)或留空视为「不修改」，update 保持原值
module Sensitive
  module_function

  # 密码/密钥出参打码：非空整体 ******（对齐 @Sensitive(password) 固定 6 星）
  def mask_password(value)
    value.nil? || value == '' ? value : '******'
  end

  # 打码值(纯 * 串)或留空视为「不修改」
  def masked_or_empty?(value)
    value.nil? || value == '' || !/\A\*+\z/.match(value.to_s).nil?
  end
end
