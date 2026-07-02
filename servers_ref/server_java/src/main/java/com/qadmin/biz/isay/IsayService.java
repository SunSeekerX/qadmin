package com.qadmin.biz.isay;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.List;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.biz.isay.dto.IsayDto;
import com.qadmin.biz.isay.entity.Isay;
import com.qadmin.biz.isay.mapper.IsayMapper;
import com.qadmin.common.PageTable;
import org.springframework.stereotype.Service;

// 随言领域服务（对齐 NestJS biz/isay isay.service.ts）。物理删，无缓存；时间显式置 UTC
@Service
public class IsayService {

  private final IsayMapper isayMapper;

  public IsayService(IsayMapper isayMapper) {
    this.isayMapper = isayMapper;
  }

  // 新增随言（createBy/updateBy 由控制器置当前用户名，时间显式 UTC，对齐 add）
  public void add(IsayDto.ReqAddIsay dto, String userName) {
    Isay isay = new Isay();
    isay.setContent(dto.getContent());
    isay.setStatus(dto.getStatus());
    isay.setCreateBy(userName);
    isay.setUpdateBy(userName);
    LocalDateTime now = LocalDateTime.now(ZoneOffset.UTC);
    isay.setCreateTime(now);
    isay.setUpdateTime(now);
    isayMapper.insert(isay);
  }

  // 编辑随言（只改 content/status，updateBy 由控制器置当前用户名，时间显式 UTC，对齐 update）
  public void update(IsayDto.ReqUpdateIsay dto, String userName) {
    Isay isay = new Isay();
    isay.setId(dto.getId());
    isay.setContent(dto.getContent());
    isay.setStatus(dto.getStatus());
    isay.setUpdateBy(userName);
    isay.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
    isayMapper.updateById(isay);
  }

  // 后台分页列表（status/keyword 过滤，createTime 降序，对齐 list）
  public PageTable list(IsayDto.ReqIsayList query) {
    QueryWrapper<Isay> qw = new QueryWrapper<>();
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    if (query.getKeyword() != null && !query.getKeyword().isEmpty()) qw.like("content", query.getKeyword());
    qw.orderByDesc("create_time");
    Page<Isay> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Isay> result = isayMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 公开分页列表（status 强制 0，只返回 id/content/createTime，keyword 模糊 content，createTime 降序，对齐 publicList）
  public PageTable publicList(IsayDto.ReqIsayList query) {
    QueryWrapper<Isay> qw = new QueryWrapper<>();
    qw.select("id", "content", "create_time");
    qw.eq("status", "0");
    if (query.getKeyword() != null && !query.getKeyword().isEmpty()) qw.like("content", query.getKeyword());
    qw.orderByDesc("create_time");
    Page<Isay> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Isay> result = isayMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 详情（对齐 findById）
  public Isay findById(Integer id) {
    return isayMapper.selectById(id);
  }

  // 批量删除（物理删，WHERE IN，对齐 delete）
  public void delete(List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    isayMapper.deleteByIds(idArr);
  }
}
