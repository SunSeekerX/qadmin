# sys_dict_data：字典数据。dict_type_dict_id 指向 sys_dict_type.dict_id，程序关联
class SysDictData < ApplicationRecord
  self.table_name = 'sys_dict_data'
  self.primary_key = 'dict_data'
end
