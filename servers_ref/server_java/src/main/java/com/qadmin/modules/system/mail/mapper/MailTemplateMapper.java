package com.qadmin.modules.system.mail.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.mail.entity.MailTemplate;
import org.apache.ibatis.annotations.Mapper;

// 邮件模板 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface MailTemplateMapper extends BaseMapper<MailTemplate> {
}
