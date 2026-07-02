# mail_template：无 association / 无 ORM 关系 / 无外键，关联由程序拼。逐字对齐 NestJS @Entity('mail_template')
class MailTemplate < ApplicationRecord
  self.table_name = 'mail_template'
  self.primary_key = 'id'
end
