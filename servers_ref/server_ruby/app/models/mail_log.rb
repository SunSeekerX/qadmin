# mail_log：无 association / 无 ORM 关系 / 无外键，关联由程序拼。逐字对齐 NestJS @Entity('mail_log')
class MailLog < ApplicationRecord
  self.table_name = 'mail_log'
  self.primary_key = 'id'
end
