package com.qadmin.modules.system.social.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.social.entity.SocialClient;
import org.apache.ibatis.annotations.Mapper;

// 社交客户端 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface SocialClientMapper extends BaseMapper<SocialClient> {
}
