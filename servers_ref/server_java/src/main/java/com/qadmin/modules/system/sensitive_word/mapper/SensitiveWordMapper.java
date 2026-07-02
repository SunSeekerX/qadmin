package com.qadmin.modules.system.sensitive_word.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.sensitive_word.entity.SensitiveWord;
import org.apache.ibatis.annotations.Mapper;

// 敏感词 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface SensitiveWordMapper extends BaseMapper<SensitiveWord> {
}
