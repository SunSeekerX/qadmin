# sensitive_word：无 association / 无 ORM 关系 / 无外键，关联由程序拼。逐字对齐 NestJS @Entity('sensitive_word')
class SensitiveWord < ApplicationRecord
  self.table_name = 'sensitive_word'
  self.primary_key = 'id'
end
