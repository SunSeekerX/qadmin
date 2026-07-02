# biz_proxy_config：代理池模块配置（config_key 唯一，health_check / transport）。逐字对齐 NestJS @Entity('biz_proxy_config')
# JSON 列 config_json 由 service 显式 JSON.parse/JSON.generate
class BizProxyConfig < ApplicationRecord
  self.table_name = 'biz_proxy_config'
  self.primary_key = 'id'
end
