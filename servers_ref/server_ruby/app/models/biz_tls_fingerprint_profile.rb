# biz_tls_fingerprint_profile：TLS 指纹配置表。逐字对齐 NestJS @Entity('biz_tls_fingerprint_profile')
# JSON 列 alpn_protocols 由 service 显式 JSON.parse/JSON.generate（AR json 列读写手动序列化跨端逐字一致）
class BizTlsFingerprintProfile < ApplicationRecord
  self.table_name = 'biz_tls_fingerprint_profile'
  self.primary_key = 'id'
end
