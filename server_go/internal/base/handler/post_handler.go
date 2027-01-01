package handler

import (
	"strconv"
	"strings"
	"time"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/middleware"
	basemodel "server_go/internal/base/model"
	"server_go/internal/base/tenant"
	"server_go/pkg/response"
	"server_go/pkg/types"
)

// ========== PostHandler ==========

type PostHandler struct{ DB *gorm.DB }

func NewPostHandler(db *gorm.DB) *PostHandler { return &PostHandler{DB: db} }

func (h *PostHandler) List(c *gin.Context) {
	var list []basemodel.SysPost
	var total int64
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	q := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysPost{}))
	if name := c.Query("postName"); name != "" {
		q = q.Where("post_name LIKE ?", "%"+name+"%")
	}
	if postCode := c.Query("postCode"); postCode != "" {
		q = q.Where("post_code LIKE ?", "%"+postCode+"%")
	}
	if status := c.Query("status"); status != "" {
		q = q.Where("status = ?", status)
	}
	if err := q.Count(&total).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	// 对齐 NestJS: order postSort ASC, createTime ASC
	if err := q.Order("post_sort ASC, create_time ASC").Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	// 对齐 NestJS: 只返回这几个字段
	rows := make([]map[string]interface{}, 0, len(list))
	for _, p := range list {
		rows = append(rows, map[string]interface{}{
			"postId":     p.PostID,
			"postCode":   p.PostCode,
			"postName":   p.PostName,
			"postSort":   p.PostSort,
			"status":     p.Status,
			"createTime": p.CreateTime,
			"createBy":   p.CreateBy,
			"remark":     p.Remark,
		})
	}
	response.OkPage(c, rows, total)
}

func (h *PostHandler) Create(c *gin.Context) {
	var post basemodel.SysPost
	if c.ShouldBindJSON(&post) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if post.PostName == "" || post.PostCode == "" {
		response.ValidationFailed(c, "岗位名称/岗位编码不能为空")
		return
	}
	if len(post.PostName) > 50 || len(post.PostCode) > 64 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	// XSS 防御：拒绝含 <script 标签的输入
	if strings.Contains(strings.ToLower(post.PostName), "<script") {
		response.ValidationFailed(c, "字段包含非法字符")
		return
	}
	// 岗位编码租户内唯一校验（对齐 NestJS PostController.add findByPostCode）
	var dup int64
	if err := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysPost{})).Where("post_code = ?", post.PostCode).Count(&dup).Error; err != nil {
		response.Fail(c, "创建失败")
		return
	}
	if dup > 0 {
		response.Fail(c, "岗位编码已存在，请更换")
		return
	}
	operator := middleware.GetUserName(c)
	post.CreateBy = operator
	post.UpdateBy = operator
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		post.TenantID = tid
	}
	now := time.Now().UTC()
	post.CreateTime = types.FlexTime{Time: now}
	post.UpdateTime = types.FlexTime{Time: now}
	if err := h.DB.Create(&post).Error; err != nil {
		response.Fail(c, "创建失败")
		return
	}
	response.Created(c)
}

func (h *PostHandler) Update(c *gin.Context) {
	var post basemodel.SysPost
	if c.ShouldBindJSON(&post) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	post.UpdateBy = middleware.GetUserName(c)
	// 租户过滤防跨租户改（对齐 NestJS addOrUpdate findById 校验）
	if err := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysPost{})).Where("post_id = ?", post.PostID).Updates(map[string]interface{}{
		"post_code":   post.PostCode,
		"post_name":   post.PostName,
		"post_sort":   post.PostSort,
		"status":      post.Status,
		"remark":      post.Remark,
		"update_by":   post.UpdateBy,
		"update_time": time.Now().UTC(),
	}).Error; err != nil {
		response.Fail(c, "更新失败")
		return
	}
	response.Ok(c)
}

func (h *PostHandler) Delete(c *gin.Context) {
	idsStr := getPathParam(c, postIDsParam, legacyPostIDParam)
	ids := strings.Split(idsStr, ",")
	// 租户过滤防跨租户删（对齐 NestJS PostService.delete）
	if err := tenant.ApplyTenant(c, h.DB.Where("post_id IN (?)", ids)).Delete(&basemodel.SysPost{}).Error; err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

func (h *PostHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("postId"))
	var post basemodel.SysPost
	if err := tenant.ApplyTenant(c, h.DB).Where("post_id = ?", id).First(&post).Error; err != nil {
		// 对齐 NestJS PostController.one：未找到返回 code 200 + data:null（与 NoticeHandler 一致）
		if err == gorm.ErrRecordNotFound {
			response.Ok(c, nil)
			return
		}
		response.Fail(c, "岗位不存在")
		return
	}
	response.Ok(c, post)
}

func (h *PostHandler) Export(c *gin.Context) {
	var list []basemodel.SysPost
	query := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysPost{}))
	if postName := c.PostForm("postName"); postName != "" {
		query = query.Where("post_name LIKE ?", "%"+postName+"%")
	}
	if postCode := c.PostForm("postCode"); postCode != "" {
		query = query.Where("post_code LIKE ?", "%"+postCode+"%")
	}
	if status := c.PostForm("status"); status != "" {
		query = query.Where("status = ?", status)
	}
	if err := query.Order("post_sort ASC, create_time ASC").Limit(10000).Find(&list).Error; err != nil {
		response.Fail(c, "导出失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(list))
	for _, item := range list {
		rows = append(rows, map[string]interface{}{
			"postId":   item.PostID,
			"postCode": item.PostCode,
			"postName": item.PostName,
			"postSort": item.PostSort,
			"status":   item.Status,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "postId", label: "岗位ID"},
		{key: "postCode", label: "岗位编码"},
		{key: "postName", label: "岗位名称"},
		{key: "postSort", label: "显示顺序"},
		{key: "status", label: "状态"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "post.xlsx", content)
}

