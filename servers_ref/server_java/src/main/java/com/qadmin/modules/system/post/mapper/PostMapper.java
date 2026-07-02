package com.qadmin.modules.system.post.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.post.entity.Post;
import org.apache.ibatis.annotations.Mapper;

// 岗位 Mapper：单表 CRUD 走 BaseMapper（物理删，租户过滤由 MybatisPlus 租户插件自动加 tenant_id）
@Mapper
public interface PostMapper extends BaseMapper<Post> {
}
