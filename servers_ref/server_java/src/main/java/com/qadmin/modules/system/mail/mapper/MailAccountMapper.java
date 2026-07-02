package com.qadmin.modules.system.mail.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.mail.entity.MailAccount;
import org.apache.ibatis.annotations.Mapper;

// 邮箱账号 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface MailAccountMapper extends BaseMapper<MailAccount> {
}
