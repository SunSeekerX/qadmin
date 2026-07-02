package com.qadmin.modules.system.dict.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.dict.entity.DictType;
import org.apache.ibatis.annotations.Mapper;

// 字典类型 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface DictTypeMapper extends BaseMapper<DictType> {
}
