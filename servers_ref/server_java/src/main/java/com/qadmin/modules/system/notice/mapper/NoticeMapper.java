package com.qadmin.modules.system.notice.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.notice.entity.Notice;
import org.apache.ibatis.annotations.Mapper;

// 通知公告 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface NoticeMapper extends BaseMapper<Notice> {
}
