# biz_isay：随言（语录/留言，全局表）。逐字对齐 NestJS @Entity('biz_isay')
class BizIsay < ApplicationRecord
  self.table_name = 'biz_isay'
  self.primary_key = 'id'
end
