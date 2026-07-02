package com.qadmin.modules.system.notify.mapper;

import java.util.List;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.notify.entity.NotifyMessage;
import org.apache.ibatis.annotations.Mapper;
import org.apache.ibatis.annotations.Insert;
import org.apache.ibatis.annotations.Param;

// 站内信消息 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface NotifyMessageMapper extends BaseMapper<NotifyMessage> {

  // 批量插入消息（单条多值 INSERT，防逐条循环；sendBatch 用）。时间 create_by/update_by 同一发送动作统一值
  // create_time/update_time 由数据库 DEFAULT CURRENT_TIMESTAMP 填充（UTC 容器墙钟）
  @Insert({
      "<script>",
      "INSERT INTO notify_message (user_id, template_id, template_code, template_nickname, template_content, template_type, read_status, create_by, update_by) VALUES ",
      "<foreach collection='rows' item='m' separator=','>",
      "(#{m.userId}, #{m.templateId}, #{m.templateCode}, #{m.templateNickname}, #{m.templateContent}, #{m.templateType}, #{m.readStatus}, #{by}, #{by})",
      "</foreach>",
      "</script>"
  })
  int insertBatch(@Param("rows") List<NotifyMessage> rows, @Param("by") String by);
}
