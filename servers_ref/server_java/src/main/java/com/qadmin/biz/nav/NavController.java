package com.qadmin.biz.nav;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;

import com.fasterxml.jackson.databind.JsonNode;
import com.qadmin.biz.nav.dto.NavDto;
import com.qadmin.biz.nav.entity.Category;
import com.qadmin.biz.nav.entity.Website;
import com.qadmin.common.DataObj;
import com.qadmin.common.PageQuery;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.Public;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import jakarta.validation.Valid;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

// 导航管理控制器（对齐 NestJS biz/nav nav.controller.ts）
// 登录可访问，无细粒度权限注解；仅 /data 为公开端点
@RestController
@RequestMapping("nav")
public class NavController {

  private final NavService navService;

  public NavController(NavService navService) {
    this.navService = navService;
  }

  // 前端展示的导航数据（公开）
  @Public
  @GetMapping("/data")
  public DataObj<List<Map<String, Object>>> getNavData() {
    return DataObj.create(navService.getFullNavData());
  }

  // 分页获取分类列表
  @GetMapping("/categories")
  public DataObj<Map<String, Object>> getCategoriesPaging(@ModelAttribute PageQuery query) {
    PageTable table = navService.getCategoriesPaging(query);
    return DataObj.create(Map.of("rows", table.getRows(), "total", table.getTotal()));
  }

  // 分类下网站分页（须声明在 /categories/{id} 之前匹配，路径更具体）
  @GetMapping("/categories/{categoryId}/websites/paging")
  public DataObj<Map<String, Object>> getWebsitesByCategoryPaging(@PathVariable Integer categoryId,
                                                                  @ModelAttribute PageQuery query) {
    PageTable table = navService.getWebsitesByCategoryPaging(categoryId, query);
    return DataObj.create(Map.of("rows", table.getRows(), "total", table.getTotal()));
  }

  // 分类下网站列表
  @GetMapping("/categories/{categoryId}/websites")
  public DataObj<List<Website>> getWebsitesByCategory(@PathVariable Integer categoryId) {
    return DataObj.create(navService.getWebsitesByCategory(categoryId));
  }

  // 分类详情
  @GetMapping("/categories/{id}")
  public DataObj<Category> getCategoryById(@PathVariable Integer id) {
    return DataObj.create(navService.getCategoryById(id));
  }

  // 创建分类
  @PostMapping("/categories")
  @RepeatSubmit
  @RequiresPermissions("biz:nav:add")
  public DataObj<Category> createCategory(@Valid @RequestBody NavDto.CreateCategory dto) {
    return DataObj.create(navService.createCategory(dto));
  }

  // 更新分类
  @PutMapping("/categories/{id}")
  @RepeatSubmit
  @RequiresPermissions("biz:nav:edit")
  public DataObj<Category> updateCategory(@PathVariable Integer id, @Valid @RequestBody NavDto.UpdateCategory dto) {
    return DataObj.create(navService.updateCategory(id, dto));
  }

  // 删除单个分类
  @DeleteMapping("/categories/{id}")
  @RequiresPermissions("biz:nav:remove")
  public Map<String, Object> deleteCategory(@PathVariable Integer id) {
    return navService.deleteCategory(id);
  }

  // 批量删除分类（body 为 JSON 数组或单个数字，前端单删/多删共用此端点）
  @DeleteMapping("/categories")
  @RequiresPermissions("biz:nav:remove")
  public Map<String, Object> bulkDeleteCategories(@RequestBody JsonNode ids) {
    return navService.deleteCategoryByIds(parseIds(ids));
  }

  // 网站列表
  @GetMapping("/websites")
  public DataObj<List<Website>> getWebsites() {
    return DataObj.create(navService.getWebsites());
  }

  // 网站详情
  @GetMapping("/websites/{id}")
  public DataObj<Website> getWebsiteById(@PathVariable Integer id) {
    return DataObj.create(navService.getWebsiteById(id));
  }

  // 创建网站
  @PostMapping("/websites")
  @RepeatSubmit
  @RequiresPermissions("biz:nav:add")
  public DataObj<Website> createWebsite(@Valid @RequestBody NavDto.CreateWebsite dto) {
    return DataObj.create(navService.createWebsite(dto));
  }

  // 更新网站
  @PutMapping("/websites/{id}")
  @RepeatSubmit
  @RequiresPermissions("biz:nav:edit")
  public DataObj<Website> updateWebsite(@PathVariable Integer id, @Valid @RequestBody NavDto.UpdateWebsite dto) {
    return DataObj.create(navService.updateWebsite(id, dto));
  }

  // 删除单个网站
  @DeleteMapping("/websites/{id}")
  @RequiresPermissions("biz:nav:remove")
  public Map<String, Object> deleteWebsite(@PathVariable Integer id) {
    return navService.deleteWebsiteById(id);
  }

  // 批量删除网站（body 为 JSON 数组或单个数字，前端单删/多删共用此端点）
  @DeleteMapping("/websites")
  @RequiresPermissions("biz:nav:remove")
  public Map<String, Object> bulkDeleteWebsites(@RequestBody JsonNode ids) {
    return navService.deleteWebsiteByIds(parseIds(ids));
  }

  // 更新排序（type 为 categories/websites）
  @PutMapping("/{type}/{id}/sort")
  @RepeatSubmit
  @RequiresPermissions("biz:nav:edit")
  public Map<String, Object> updateSort(@PathVariable String type,
                                        @PathVariable Integer id,
                                        @RequestBody NavDto.UpdateSort dto) {
    String t = "categories".equals(type) ? "category" : "website";
    return navService.updateSort(t, id, dto.getSort());
  }

  // 检查 URL 是否有效
  @GetMapping("/check-url")
  public DataObj<Map<String, Object>> checkUrl(@RequestParam String url) {
    return DataObj.create(Map.of("success", navService.checkUrl(url)));
  }

  // 获取网站图标（详情返回字符串）
  @GetMapping("/favicon")
  public DataObj<String> getFavicon(@RequestParam String url) {
    return DataObj.create(navService.getFavicon(url));
  }

  // body → id 列表：兼容 JSON 数组 [1,2]、单个数字 5、逗号串 "1,2"（前端 row.id||ids.value 两种形态）
  private List<Integer> parseIds(JsonNode ids) {
    List<Integer> list = new ArrayList<>();
    if (ids == null || ids.isNull()) return list;
    if (ids.isArray()) {
      for (JsonNode node : ids) list.add(node.asInt());
      return list;
    }
    if (ids.isNumber()) {
      list.add(ids.asInt());
      return list;
    }
    String text = ids.asText();
    if (text == null || text.isEmpty()) return list;
    for (String s : text.split(",")) {
      String t = s.trim();
      if (!t.isEmpty()) list.add(Integer.valueOf(t));
    }
    return list;
  }
}
