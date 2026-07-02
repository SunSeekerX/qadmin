# sys_dict_type：字典类型。关联 sys_dict_data 由程序按 dict_type_dict_id 关联
class SysDictType < ApplicationRecord
  self.table_name = 'sys_dict_type'
  self.primary_key = 'dict_id'
end
