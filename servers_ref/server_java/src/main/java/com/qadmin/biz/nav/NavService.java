package com.qadmin.biz.nav;

import java.util.ArrayList;
import java.util.Comparator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.biz.nav.dto.NavDto;
import com.qadmin.biz.nav.entity.Category;
import com.qadmin.biz.nav.entity.Website;
import com.qadmin.biz.nav.mapper.CategoryMapper;
import com.qadmin.biz.nav.mapper.WebsiteMapper;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageQuery;
import com.qadmin.common.PageTable;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// 导航领域服务（对齐 NestJS biz/nav nav.service.ts）。物理删，无缓存；删分类级联删其下网站
@Service
public class NavService {

  private static final Logger log = LoggerFactory.getLogger(NavService.class);
  private final CategoryMapper categoryMapper;
  private final WebsiteMapper websiteMapper;

  public NavService(CategoryMapper categoryMapper, WebsiteMapper websiteMapper) {
    this.categoryMapper = categoryMapper;
    this.websiteMapper = websiteMapper;
  }

  // ========== 分类 ==========

  // 全部分类（sort 升序，对齐 getCategories）
  public List<Category> getCategories() {
    QueryWrapper<Category> qw = new QueryWrapper<>();
    qw.orderByAsc("sort");
    return categoryMapper.selectList(qw);
  }

  // 分页分类（sort 升序、createTime 升序，对齐 getCategoriesPaging）
  public PageTable getCategoriesPaging(PageQuery query) {
    QueryWrapper<Category> qw = new QueryWrapper<>();
    qw.orderByAsc("sort").orderByAsc("create_time");
    Page<Category> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Category> result = categoryMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 分类详情（不存在抛错，对齐 getCategoryById）
  public Category getCategoryById(Integer id) {
    Category category = categoryMapper.selectById(id);
    if (category == null) throw new ApiException("分类ID " + id + " 不存在");
    return category;
  }

  // 新增分类（sort 缺省 0，对齐 createCategory）
  public Category createCategory(NavDto.CreateCategory dto) {
    Category category = new Category();
    category.setName(dto.getName());
    category.setSort(dto.getSort() == null ? 0 : dto.getSort());
    category.setRemark(dto.getRemark());
    categoryMapper.insert(category);
    return category;
  }

  // 编辑分类（合并非空字段后保存，对齐 updateCategory）
  public Category updateCategory(Integer id, NavDto.UpdateCategory dto) {
    Category category = getCategoryById(id);
    if (dto.getName() != null) category.setName(dto.getName());
    if (dto.getSort() != null) category.setSort(dto.getSort());
    if (dto.getRemark() != null) category.setRemark(dto.getRemark());
    categoryMapper.updateById(category);
    return category;
  }

  // 删除分类（级联删其下网站，对齐 deleteCategory）
  public Map<String, Object> deleteCategory(Integer id) {
    getCategoryById(id);
    QueryWrapper<Website> wqw = new QueryWrapper<>();
    wqw.eq("categoryId", id);
    websiteMapper.delete(wqw);
    categoryMapper.deleteById(id);
    return Map.of("success", true);
  }

  // 批量删除分类（级联删其下网站，对齐 deleteCategoryByIds）
  public Map<String, Object> deleteCategoryByIds(List<Integer> ids) {
    if (ids == null || ids.isEmpty()) return Map.of("success", true);
    QueryWrapper<Website> wqw = new QueryWrapper<>();
    wqw.in("categoryId", ids);
    websiteMapper.delete(wqw);
    categoryMapper.deleteByIds(ids);
    return Map.of("success", true);
  }

  // ========== 网站 ==========

  // 全部网站（sort 升序，对齐 getWebsites）
  public List<Website> getWebsites() {
    QueryWrapper<Website> qw = new QueryWrapper<>();
    qw.orderByAsc("sort");
    return websiteMapper.selectList(qw);
  }

  // 网站详情（不存在抛错，对齐 getWebsiteById）
  public Website getWebsiteById(Integer id) {
    Website website = websiteMapper.selectById(id);
    if (website == null) throw new ApiException("网站ID " + id + " 不存在");
    return website;
  }

  // 分类下网站（sort 升序，对齐 getWebsitesByCategory）
  public List<Website> getWebsitesByCategory(Integer categoryId) {
    QueryWrapper<Website> qw = new QueryWrapper<>();
    qw.eq("categoryId", categoryId).orderByAsc("sort");
    return websiteMapper.selectList(qw);
  }

  // 分类下网站分页（sort 升序、createTime 升序，对齐 getWebsitesByCategoryPaging）
  public PageTable getWebsitesByCategoryPaging(Integer categoryId, PageQuery query) {
    QueryWrapper<Website> qw = new QueryWrapper<>();
    qw.eq("categoryId", categoryId).orderByAsc("sort").orderByAsc("create_time");
    Page<Website> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Website> result = websiteMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 新增网站（校验分类存在，sort 缺省 0，对齐 createWebsite）
  public Website createWebsite(NavDto.CreateWebsite dto) {
    getCategoryById(dto.getCategoryId());
    Website website = new Website();
    website.setName(dto.getName());
    website.setDescription(dto.getDescription());
    website.setUrl(dto.getUrl());
    website.setColor(dto.getColor());
    website.setSort(dto.getSort() == null ? 0 : dto.getSort());
    website.setCategoryId(dto.getCategoryId());
    website.setRemark(dto.getRemark());
    websiteMapper.insert(website);
    return website;
  }

  // 编辑网站（改分类时校验新分类存在，合并非空字段，对齐 updateWebsite）
  public Website updateWebsite(Integer id, NavDto.UpdateWebsite dto) {
    Website website = getWebsiteById(id);
    if (dto.getCategoryId() != null) {
      getCategoryById(dto.getCategoryId());
      website.setCategoryId(dto.getCategoryId());
    }
    if (dto.getName() != null) website.setName(dto.getName());
    if (dto.getDescription() != null) website.setDescription(dto.getDescription());
    if (dto.getUrl() != null) website.setUrl(dto.getUrl());
    if (dto.getColor() != null) website.setColor(dto.getColor());
    if (dto.getSort() != null) website.setSort(dto.getSort());
    if (dto.getRemark() != null) website.setRemark(dto.getRemark());
    websiteMapper.updateById(website);
    return website;
  }

  // 删除网站（不存在抛错，对齐 deleteWebsiteById）
  public Map<String, Object> deleteWebsiteById(Integer id) {
    getWebsiteById(id);
    websiteMapper.deleteById(id);
    return Map.of("success", true);
  }

  // 批量删除网站（对齐 deleteWebsiteByIds）
  public Map<String, Object> deleteWebsiteByIds(List<Integer> ids) {
    if (ids == null || ids.isEmpty()) return Map.of("success", true);
    websiteMapper.deleteByIds(ids);
    return Map.of("success", true);
  }

  // 更新排序（对齐 updateSort，type 为 category/website）
  public Map<String, Object> updateSort(String type, Integer id, Integer sort) {
    if ("category".equals(type)) {
      Category category = new Category();
      category.setId(id);
      category.setSort(sort);
      categoryMapper.updateById(category);
    } else {
      Website website = new Website();
      website.setId(id);
      website.setSort(sort);
      websiteMapper.updateById(website);
    }
    return Map.of("success", true);
  }

  // 完整导航数据（分类聚合其下网站，均按 sort 升序，对齐 getFullNavData 投影字段）
  public List<Map<String, Object>> getFullNavData() {
    List<Category> categories = getCategories();
    List<Website> websites = getWebsites();
    List<Map<String, Object>> data = new ArrayList<>();
    for (Category category : categories) {
      List<Map<String, Object>> items = new ArrayList<>();
      for (Website website : websites) {
        if (!category.getId().equals(website.getCategoryId())) continue;
        Map<String, Object> item = new LinkedHashMap<>();
        item.put("id", website.getId());
        item.put("name", website.getName());
        item.put("description", website.getDescription());
        item.put("url", website.getUrl());
        item.put("color", website.getColor());
        item.put("sort", website.getSort());
        items.add(item);
      }
      items.sort(Comparator.comparingInt(m -> (Integer) m.get("sort")));
      Map<String, Object> node = new LinkedHashMap<>();
      node.put("id", category.getId());
      node.put("name", category.getName());
      node.put("sort", category.getSort());
      node.put("items", items);
      data.add(node);
    }
    data.sort(Comparator.comparingInt(m -> (Integer) m.get("sort")));
    return data;
  }

  // 检查 URL 是否有效（HEAD 请求，对齐 NestJS checkUrl，失败返回 false）
  // SSRF：对齐 NestJS 轻量防护（字面量内网黑名单+超时+禁 redirect），不做 DNS/IP-pin（决策见 NestJS nav.service.ts 人工决策标记）
  public boolean checkUrl(String url) {
    try {
      java.net.URI uri = java.net.URI.create(url);
      if (isBlockedSsrfHost(uri.getHost())) return false;
      java.net.http.HttpClient client = java.net.http.HttpClient.newBuilder()
          .followRedirects(java.net.http.HttpClient.Redirect.NEVER)
          .connectTimeout(java.time.Duration.ofSeconds(5))
          .build();
      java.net.http.HttpRequest request = java.net.http.HttpRequest.newBuilder()
          .uri(uri)
          .timeout(java.time.Duration.ofSeconds(5))
          .method("HEAD", java.net.http.HttpRequest.BodyPublishers.noBody())
          .build();
      java.net.http.HttpResponse<Void> response = client.send(request, java.net.http.HttpResponse.BodyHandlers.discarding());
      int code = response.statusCode();
      return code >= 200 && code < 300;
    } catch (Exception e) {
      log.error("检查 URL 有效性失败 url={}", url, e);
      return false;
    }
  }

  // 拦截指向本机/内网/云元数据的 host，防 SSRF（字面量判断，不做 DNS 解析；对齐 NestJS isBlockedSsrfHost）
  private boolean isBlockedSsrfHost(String host) {
    if (host == null) return true;
    String h = host.toLowerCase().replaceAll("^\\[|\\]$", "");
    if (h.equals("localhost") || h.equals("::1") || h.endsWith(".local") || h.endsWith(".internal")) return true;
    java.util.regex.Matcher m = java.util.regex.Pattern.compile("^(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})$").matcher(h);
    if (!m.matches()) return false;
    int a = Integer.parseInt(m.group(1));
    int b = Integer.parseInt(m.group(2));
    if (a == 0 || a == 127 || a == 10) return true;
    if (a == 172 && b >= 16 && b <= 31) return true;
    if (a == 192 && b == 168) return true;
    if (a == 169 && b == 254) return true;
    return false;
  }

  // 获取网站图标（Google favicon 服务，对齐 getFavicon，失败返回空串）
  public String getFavicon(String url) {
    try {
      String domain = java.net.URI.create(url).toURL().getHost();
      return "https://www.google.com/s2/favicons?domain=" + domain + "&sz=64";
    } catch (Exception e) {
      log.error("获取网站图标失败 url={}", url, e);
      return "";
    }
  }
}
