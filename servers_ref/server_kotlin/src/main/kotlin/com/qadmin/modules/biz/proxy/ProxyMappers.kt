package com.qadmin.modules.biz.proxy

import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Mapper

// 代理池各表 Mapper（单表 CRUD 走 MyBatis-Plus BaseMapper）。

@Mapper
interface ProxyPoolMapper : BaseMapper<ProxyPoolEntity>

@Mapper
interface ProxyGroupMapper : BaseMapper<ProxyGroupEntity>

@Mapper
interface ProxyGroupRelMapper : BaseMapper<ProxyGroupRelEntity>

@Mapper
interface TlsFingerprintProfileMapper : BaseMapper<TlsFingerprintProfileEntity>

@Mapper
interface ProxyConfigMapper : BaseMapper<ProxyConfigEntity>
