package com.qadmin.modules.infra.file.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.infra.file.entity.FileRecord;
import org.apache.ibatis.annotations.Mapper;

// 文件记录 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface FileRecordMapper extends BaseMapper<FileRecord> {
}
