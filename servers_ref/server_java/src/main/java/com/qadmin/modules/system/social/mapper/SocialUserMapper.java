package com.qadmin.modules.system.social.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.social.entity.SocialUser;
import org.apache.ibatis.annotations.Mapper;

// 社交用户 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface SocialUserMapper extends BaseMapper<SocialUser> {
}
