# social_client：无 association / 无 ORM 关系 / 无外键，关联由程序拼。逐字对齐 NestJS @Entity('social_client')
class SocialClient < ApplicationRecord
  self.table_name = 'social_client'
  self.primary_key = 'id'
  self.inheritance_column = :_type_disabled # type 列是业务字段，禁用 STI
end
