# biz_proxy_group：代理分组。逐字对齐 NestJS @Entity('biz_proxy_group')
class BizProxyGroup < ApplicationRecord
  self.table_name = 'biz_proxy_group'
  self.primary_key = 'id'
end
