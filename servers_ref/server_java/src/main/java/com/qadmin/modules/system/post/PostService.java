package com.qadmin.modules.system.post;

import java.util.ArrayList;
import java.util.List;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.common.TenantContext;
import com.qadmin.modules.system.post.dto.PostDto;
import com.qadmin.modules.system.post.entity.Post;
import com.qadmin.modules.system.post.mapper.PostMapper;
import org.springframework.stereotype.Service;

// 岗位领域服务（对齐 NestJS post.service.ts）。post 在租户表白名单，查询/删除由租户插件自动加 tenant_id 过滤
@Service
public class PostService {

  private final PostMapper postMapper;

  public PostService(PostMapper postMapper) {
    this.postMapper = postMapper;
  }

  // 通过岗位编码查询（同租户，对齐 findByPostCode；查重用，可排除自身 postId）
  public Post findByPostCode(String postCode, Integer excludePostId) {
    QueryWrapper<Post> qw = new QueryWrapper<>();
    qw.eq("post_code", postCode);
    if (excludePostId != null) qw.ne("post_id", excludePostId);
    qw.last("LIMIT 1");
    return postMapper.selectOne(qw);
  }

  // 通过 id 查（同租户，对齐 findById）
  public Post findById(Integer postId) {
    return postMapper.selectById(postId);
  }

  // 分页查询岗位列表（对齐 list，post_sort 升序、create_time 升序）
  public PageTable list(PostDto.ReqPostList query) {
    QueryWrapper<Post> qw = new QueryWrapper<>();
    if (query.getPostCode() != null && !query.getPostCode().isEmpty()) qw.like("post_code", query.getPostCode());
    if (query.getPostName() != null && !query.getPostName().isEmpty()) qw.like("post_name", query.getPostName());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("post_sort").orderByAsc("create_time");
    Page<Post> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Post> result = postMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 全部岗位列表（新增/编辑用户下拉用，同租户，post_sort 升序）。对齐 NestJS user.controller 里 postService.list 取全量 rows
  public List<Post> listAll() {
    QueryWrapper<Post> qw = new QueryWrapper<>();
    qw.orderByAsc("post_sort").orderByAsc("create_time");
    return postMapper.selectList(qw);
  }

  // 新增岗位（对齐 addOrUpdate 新增分支，编码查重 + 设当前租户）
  public void add(PostDto.ReqAddPost dto) {
    if (findByPostCode(dto.getPostCode(), null) != null) throw new ApiException("岗位编码已存在，请更换");
    Post post = new Post();
    post.setPostCode(dto.getPostCode());
    post.setPostName(dto.getPostName());
    post.setPostSort(dto.getPostSort());
    post.setStatus(dto.getStatus());
    post.setRemark(dto.getRemark());
    Integer tenantId = TenantContext.get();
    post.setTenantId(tenantId == null ? 0 : tenantId);
    // createTime/updateTime/createBy/updateBy/version 由 MetaObjectHandler 自动填充
    postMapper.insert(post);
  }

  // 编辑岗位（对齐 addOrUpdate 编辑分支，存在性+租户校验，编码查重排除自身）
  public void update(PostDto.ReqUpdatePost dto) {
    Post exist = postMapper.selectById(dto.getPostId());
    if (exist == null) throw new ApiException("岗位不存在或不属于当前租户");
    if (findByPostCode(dto.getPostCode(), dto.getPostId()) != null) throw new ApiException("岗位编码已存在，请更换");
    Post post = new Post();
    post.setPostId(dto.getPostId());
    post.setPostCode(dto.getPostCode());
    post.setPostName(dto.getPostName());
    post.setPostSort(dto.getPostSort());
    post.setStatus(dto.getStatus());
    post.setRemark(dto.getRemark());
    // updateTime/updateBy 由 MetaObjectHandler 自动填充
    postMapper.updateById(post);
  }

  // 通过 id 数组删除（物理删，租户插件自动过滤防跨租户删，对齐 delete）
  public void delete(List<Integer> postIdArr) {
    if (postIdArr == null || postIdArr.isEmpty()) return;
    QueryWrapper<Post> qw = new QueryWrapper<>();
    qw.in("post_id", postIdArr);
    postMapper.delete(qw);
  }

  // 归属校验：返回数量必须与入参一致，否则说明含外租户岗位，直接拒绝（不静默丢弃，对齐 resolvePosts）
  // 用于新增/编辑用户时校验 postIds，防止绑定到别租户的岗位（租户插件自动加 tenant_id 过滤）
  public List<Integer> resolvePosts(List<Integer> postIds) {
    if (postIds == null || postIds.isEmpty()) return new ArrayList<>();
    QueryWrapper<Post> qw = new QueryWrapper<>();
    qw.select("post_id").in("post_id", postIds);
    List<Post> rows = postMapper.selectList(qw);
    if (rows.size() != postIds.size()) throw new ApiException("存在不属于当前租户的岗位，操作被拒绝");
    List<Integer> valid = new ArrayList<>();
    for (Post row : rows) valid.add(row.getPostId());
    return valid;
  }
}
