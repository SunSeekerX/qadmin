package com.qadmin.modules.system.dict

import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Mapper
import org.apache.ibatis.annotations.Param
import org.apache.ibatis.annotations.Select

@Mapper
interface DictDataMapper : BaseMapper<DictDataEntity> {

    // 按字典类型编码取启用字典项（程序关联 sys_dict_type）
    @Select(
        "SELECT dd.* FROM sys_dict_data dd INNER JOIN sys_dict_type dt ON dt.dict_id = dd.dict_type_dict_id " +
            "WHERE dt.dict_type = #{dictType} AND dd.status = '0' ORDER BY dd.dict_sort ASC",
    )
    fun selectByDictType(@Param("dictType") dictType: String): List<DictDataEntity>
}
