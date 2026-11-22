package com.qadmin.modules.monitor.frontend.mapper;
import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.baomidou.mybatisplus.annotation.InterceptorIgnore;
import com.qadmin.modules.monitor.frontend.FrontendConfigEntity;
import org.apache.ibatis.annotations.Mapper;
@Mapper @InterceptorIgnore(tenantLine="true")
public interface FrontendConfigMapper extends BaseMapper<FrontendConfigEntity> {}
