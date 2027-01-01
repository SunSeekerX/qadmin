package nav

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/middleware"
	"server_go/internal/biz/nav/model"
	"server_go/pkg/response"
)

// CategoryBody 分类新增/编辑请求
type CategoryBody struct {
	Name   *string `json:"name"`
	Sort   *int    `json:"sort"`
	Remark *string `json:"remark"`
}

// WebsiteBody 网站新增/编辑请求
type WebsiteBody struct {
	Name        *string `json:"name"`
	Description *string `json:"description"`
	URL         *string `json:"url"`
	Color       *string `json:"color"`
	Sort        *int    `json:"sort"`
	CategoryID  *int    `json:"categoryId"`
	Remark      *string `json:"remark"`
}

// UpdateSortReq 更新排序请求
type UpdateSortReq struct {
	Sort *int `json:"sort"`
}

// NavHandler 导航管理控制器（薄壳），对齐 NestJS NavController（路由前缀 /nav）
type NavHandler struct{ Svc *NavService }

func NewNavHandler(svc *NavService) *NavHandler { return &NavHandler{Svc: svc} }

// ========== 前端展示数据（公开） ==========

func (h *NavHandler) GetNavData(c *gin.Context) {
	data, err := h.Svc.GetFullNavData()
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, data)
}

// ========== 分类 ==========

func (h *NavHandler) GetCategoriesPaging(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	if pageNum < 1 {
		pageNum = 1
	}
	name := strings.TrimSpace(c.Query("name"))
	remark := strings.TrimSpace(c.Query("remark"))
	rows, total, err := h.Svc.GetCategoriesPaging(name, remark, (pageNum-1)*pageSize, pageSize)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *NavHandler) GetCategoryByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	cat, err := h.Svc.GetCategoryByID(id)
	if err != nil {
		response.Fail(c, "分类不存在")
		return
	}
	response.Ok(c, cat)
}

func (h *NavHandler) CreateCategory(c *gin.Context) {
	var body CategoryBody
	if c.ShouldBindJSON(&body) != nil || body.Name == nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if len(*body.Name) < 2 || len(*body.Name) > 50 {
		response.ValidationFailed(c, "分类名称长度应为2-50")
		return
	}
	cat := &model.BizNavCategory{Name: *body.Name}
	if body.Sort != nil {
		cat.Sort = *body.Sort
	}
	if body.Remark != nil {
		cat.Remark = *body.Remark
	}
	if err := h.Svc.CreateCategory(cat, middleware.GetUserName(c)); err != nil {
		response.Fail(c, "创建失败")
		return
	}
	response.Created(c, cat)
}

func (h *NavHandler) UpdateCategory(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	var body CategoryBody
	if c.ShouldBindJSON(&body) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	fields := map[string]any{}
	if body.Name != nil {
		fields["name"] = *body.Name
	}
	if body.Sort != nil {
		fields["sort"] = *body.Sort
	}
	if body.Remark != nil {
		fields["remark"] = *body.Remark
	}
	if err := h.Svc.UpdateCategory(id, fields, middleware.GetUserName(c)); err != nil {
		response.Fail(c, "更新失败")
		return
	}
	cat, _ := h.Svc.GetCategoryByID(id)
	response.Ok(c, cat)
}

func (h *NavHandler) DeleteCategory(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	if err := h.Svc.DeleteCategory(id); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c, gin.H{"success": true})
}

func (h *NavHandler) BulkDeleteCategories(c *gin.Context) {
	ids := parseIDArray(c)
	if err := h.Svc.DeleteCategoryByIDs(ids); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c, gin.H{"success": true})
}

// ========== 网站 ==========

func (h *NavHandler) GetWebsites(c *gin.Context) {
	list, err := h.Svc.GetWebsites()
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, list)
}

func (h *NavHandler) GetWebsiteByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	w, err := h.Svc.GetWebsiteByID(id)
	if err != nil {
		response.Fail(c, "网站不存在")
		return
	}
	response.Ok(c, w)
}

func (h *NavHandler) GetWebsitesByCategory(c *gin.Context) {
	categoryID, _ := strconv.Atoi(c.Param("id"))
	list, err := h.Svc.GetWebsitesByCategory(categoryID)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, list)
}

func (h *NavHandler) GetWebsitesByCategoryPaging(c *gin.Context) {
	categoryID, _ := strconv.Atoi(c.Param("id"))
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	if pageNum < 1 {
		pageNum = 1
	}
	name := strings.TrimSpace(c.Query("name"))
	url := strings.TrimSpace(c.Query("url"))
	rows, total, err := h.Svc.GetWebsitesByCategoryPaging(categoryID, name, url, (pageNum-1)*pageSize, pageSize)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *NavHandler) CreateWebsite(c *gin.Context) {
	var body WebsiteBody
	if c.ShouldBindJSON(&body) != nil || body.Name == nil || body.URL == nil || body.CategoryID == nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if len(*body.Name) < 2 || len(*body.Name) > 100 {
		response.ValidationFailed(c, "网站名称长度应为2-100")
		return
	}
	if len(*body.URL) == 0 || (!strings.HasPrefix(*body.URL, "http://") && !strings.HasPrefix(*body.URL, "https://")) {
		response.ValidationFailed(c, "URL 必须以 http:// 或 https:// 开头")
		return
	}
	if body.Description != nil && (len(*body.Description) < 2 || len(*body.Description) > 200) {
		response.ValidationFailed(c, "网站描述长度应为2-200")
		return
	}
	if body.Color != nil && *body.Color != "" {
		color := *body.Color
		if len(color) != 7 || color[0] != '#' {
			response.ValidationFailed(c, "颜色格式应为 #RRGGBB")
			return
		}
		for _, ch := range color[1:] {
			if !((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')) {
				response.ValidationFailed(c, "颜色格式应为 #RRGGBB")
				return
			}
		}
	}
	w := &model.BizNavWebsite{Name: *body.Name, URL: *body.URL, CategoryID: *body.CategoryID}
	if body.Description != nil {
		w.Description = *body.Description
	}
	if body.Color != nil {
		w.Color = *body.Color
	}
	if body.Sort != nil {
		w.Sort = *body.Sort
	}
	if body.Remark != nil {
		w.Remark = *body.Remark
	}
	if err := h.Svc.CreateWebsite(w, middleware.GetUserName(c)); err != nil {
		response.Fail(c, "创建失败")
		return
	}
	response.Created(c, w)
}

func (h *NavHandler) UpdateWebsite(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	var body WebsiteBody
	if c.ShouldBindJSON(&body) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	fields := map[string]any{}
	if body.Name != nil {
		fields["name"] = *body.Name
	}
	if body.Description != nil {
		fields["description"] = *body.Description
	}
	if body.URL != nil {
		fields["url"] = *body.URL
	}
	if body.Color != nil {
		fields["color"] = *body.Color
	}
	if body.Sort != nil {
		fields["sort"] = *body.Sort
	}
	if body.CategoryID != nil {
		fields["categoryId"] = *body.CategoryID
	}
	if body.Remark != nil {
		fields["remark"] = *body.Remark
	}
	if err := h.Svc.UpdateWebsite(id, fields, body.CategoryID, middleware.GetUserName(c)); err != nil {
		response.Fail(c, "更新失败")
		return
	}
	w, _ := h.Svc.GetWebsiteByID(id)
	response.Ok(c, w)
}

func (h *NavHandler) DeleteWebsite(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	if err := h.Svc.DeleteWebsiteByID(id); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c, gin.H{"success": true})
}

func (h *NavHandler) BulkDeleteWebsites(c *gin.Context) {
	ids := parseIDArray(c)
	if err := h.Svc.DeleteWebsiteByIDs(ids); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c, gin.H{"success": true})
}

// ========== 通用 ==========

// UpdateCategorySort / UpdateWebsiteSort 更新排序（对齐 NestJS /:type/:id/sort 的两种 type）
func (h *NavHandler) UpdateCategorySort(c *gin.Context) { h.updateSort(c, "category") }
func (h *NavHandler) UpdateWebsiteSort(c *gin.Context)  { h.updateSort(c, "website") }

func (h *NavHandler) updateSort(c *gin.Context, internalType string) {
	id, _ := strconv.Atoi(c.Param("id"))
	var body UpdateSortReq
	if c.ShouldBindJSON(&body) != nil || body.Sort == nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.UpdateSort(internalType, id, *body.Sort); err != nil {
		response.Fail(c, "更新失败")
		return
	}
	response.Ok(c, gin.H{"success": true})
}

func (h *NavHandler) CheckURL(c *gin.Context) {
	response.Ok(c, gin.H{"success": h.Svc.CheckURL(c.Query("url"))})
}

func (h *NavHandler) GetFavicon(c *gin.Context) {
	response.Ok(c, h.Svc.GetFavicon(c.Query("url")))
}

// parseIDArray 解析批量删除的 body：支持 JSON 数组 [1,2,3] 或逗号分隔字符串
func parseIDArray(c *gin.Context) []int {
	var arr []int
	if c.ShouldBindJSON(&arr) == nil {
		return arr
	}
	// 回退：逗号分隔字符串
	raw := strings.TrimSpace(c.PostForm("ids"))
	if raw == "" {
		return nil
	}
	for _, part := range strings.Split(raw, ",") {
		if n, err := strconv.Atoi(strings.TrimSpace(part)); err == nil {
			arr = append(arr, n)
		}
	}
	return arr
}
