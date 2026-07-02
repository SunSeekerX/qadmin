package com.qadmin.modules.system.social.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.social.entity.SocialUserBind;
import org.apache.ibatis.annotations.Mapper;

// 社交账号绑定 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface SocialUserBindMapper extends BaseMapper<SocialUserBind> {
}
