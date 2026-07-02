package com.qadmin.modules.system.uipref.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.uipref.entity.SysUiPref;
import org.apache.ibatis.annotations.Mapper;

// 后台用户界面偏好 Mapper：单表 CRUD 走 BaseMapper（非租户表，按 user_id 读写）
@Mapper
public interface SysUiPrefMapper extends BaseMapper<SysUiPref> {
}
