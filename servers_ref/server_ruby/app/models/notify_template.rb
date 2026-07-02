# notify_template：无 association / 无 ORM 关系 / 无外键，关联由程序拼。逐字对齐 NestJS @Entity('notify_template')
class NotifyTemplate < ApplicationRecord
  self.table_name = 'notify_template'
  self.primary_key = 'id'
  self.inheritance_column = :_type_disabled # type 列是业务字段，禁用 STI
end
