package com.qadmin.modules.system.notify

import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Insert
import org.apache.ibatis.annotations.Mapper

@Mapper
interface NotifyMessageMapper : BaseMapper<NotifyMessageEntity> {

    // 批量插入（单条 INSERT ... VALUES (...),(...)，对齐 NestJS createQueryBuilder().insert().values(messages).execute()）
    // 批量 INSERT 不触发 MetaObjectHandler，审计列由调用方显式设置；create_by/update_by/remark 有 NOT NULL DEFAULT ''，
    // 填空字符串而非 null 以对齐单行 insert 时 MetaObjectHandler 的填充行为
    @Insert("""<script>
INSERT INTO notify_message
  (user_id, template_id, template_code, template_nickname, template_content, template_type, read_status,
   create_time, update_time, create_by, update_by, remark)
VALUES
<foreach collection="list" item="m" separator=",">
  (#{m.userId}, #{m.templateId}, #{m.templateCode}, #{m.templateNickname}, #{m.templateContent}, #{m.templateType}, #{m.readStatus},
   #{m.createTime}, #{m.updateTime},
   #{m.createBy,jdbcType=VARCHAR}, #{m.updateBy,jdbcType=VARCHAR}, #{m.remark,jdbcType=VARCHAR})
</foreach>
</script>""")
    fun insertBatch(list: List<NotifyMessageEntity>): Int
}
