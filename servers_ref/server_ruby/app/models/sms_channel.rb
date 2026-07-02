# sms_channel：无 association / 无 ORM 关系 / 无外键，关联由程序拼。逐字对齐 NestJS @Entity('sms_channel')
class SmsChannel < ApplicationRecord
  self.table_name = 'sms_channel'
  self.primary_key = 'id'
end
