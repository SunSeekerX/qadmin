package com.qadmin.modules.infra.file.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.infra.file.entity.FileConfig;
import org.apache.ibatis.annotations.Mapper;

// 文件存储配置 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface FileConfigMapper extends BaseMapper<FileConfig> {
}
