package com.qadmin.modules.system.tenant.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.tenant.entity.TenantPackage;
import org.apache.ibatis.annotations.Mapper;

// 租户套餐 Mapper：单表 CRUD 走 BaseMapper
@Mapper
public interface TenantPackageMapper extends BaseMapper<TenantPackage> {
}
