# sms_template：无 association / 无 ORM 关系 / 无外键，关联由程序拼。逐字对齐 NestJS @Entity('sms_template')
class SmsTemplate < ApplicationRecord
  self.table_name = 'sms_template'
  self.primary_key = 'id'
end
