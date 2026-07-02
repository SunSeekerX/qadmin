# mail_account：无 association / 无 ORM 关系 / 无外键，关联由程序拼。逐字对齐 NestJS @Entity('mail_account')
class MailAccount < ApplicationRecord
  self.table_name = 'mail_account'
  self.primary_key = 'id'
end
