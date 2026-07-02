# social_user：无 association / 无 ORM 关系 / 无外键，关联由程序拼。逐字对齐 NestJS @Entity('social_user')
class SocialUser < ApplicationRecord
  self.table_name = 'social_user'
  self.primary_key = 'id'
end
