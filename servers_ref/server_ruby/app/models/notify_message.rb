# notify_message：无 association / 无 ORM 关系 / 无外键，关联由程序拼。逐字对齐 NestJS @Entity('notify_message')
class NotifyMessage < ApplicationRecord
  self.table_name = 'notify_message'
  self.primary_key = 'id'
end
