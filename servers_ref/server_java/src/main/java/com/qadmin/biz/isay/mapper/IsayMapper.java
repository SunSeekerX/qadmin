package com.qadmin.biz.isay.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.biz.isay.entity.Isay;
import org.apache.ibatis.annotations.Mapper;

// 随言 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface IsayMapper extends BaseMapper<Isay> {
}
