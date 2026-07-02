package com.qadmin.modules.system.tenant.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.tenant.entity.Tenant;
import org.apache.ibatis.annotations.Mapper;

// 租户 Mapper：单表 CRUD 走 BaseMapper（sys_tenant 不参与租户隔离）
@Mapper
public interface TenantMapper extends BaseMapper<Tenant> {
}
