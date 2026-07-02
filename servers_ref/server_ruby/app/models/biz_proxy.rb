# biz_proxy：代理池表。逐字对齐 NestJS @Entity('biz_proxy')
# JSON 列 transport_config 由 service 显式 JSON.parse/JSON.generate（AR 7 json 列读写需手动序列化以跨端逐字一致）
class BizProxy < ApplicationRecord
  self.table_name = 'biz_proxy'
  self.primary_key = 'id'
end
