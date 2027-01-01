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

// ========== NoticeHandler ==========

type NoticeHandler struct{ DB *gorm.DB }

func NewNoticeHandler(db *gorm.DB) *NoticeHandler { return &NoticeHandler{DB: db} }

func (h *NoticeHandler) List(c *gin.Context) {
	var list []basemodel.SysNotice
	var total int64
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	q := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysNotice{}))
	if title := c.Query("noticeTitle"); title != "" {
		q = q.Where("notice_title LIKE ?", "%"+title+"%")
	}
	if createBy := c.Query("createBy"); createBy != "" {
		q = q.Where("create_by LIKE ?", "%"+createBy+"%")
	}
	if noticeType := c.Query("noticeType"); noticeType != "" {
		q = q.Where("notice_type = ?", noticeType)
	}
	if err := q.Count(&total).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	if err := q.Order("notice_id DESC").Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	// 对齐 NestJS: 只返回这几个字段
	noticeRows := make([]map[string]interface{}, 0, len(list))
	for _, n := range list {
		noticeRows = append(noticeRows, map[string]interface{}{
			"noticeId":    n.NoticeID,
			"noticeTitle": n.NoticeTitle,
			"noticeType":  n.NoticeType,
			"status":      n.Status,
			"createBy":    n.CreateBy,
			"createTime":  n.CreateTime,
		})
	}
	response.OkPage(c, noticeRows, total)
}

func (h *NoticeHandler) Create(c *gin.Context) {
	var notice basemodel.SysNotice
	if c.ShouldBindJSON(&notice) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if notice.NoticeTitle == "" || notice.NoticeType == "" {
		response.ValidationFailed(c, "公告标题/类型不能为空")
		return
	}
	if len(notice.NoticeTitle) > 50 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	operator := middleware.GetUserName(c)
	notice.CreateBy = operator
	notice.UpdateBy = operator
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		notice.TenantID = tid
	}
	now := time.Now().UTC()
	notice.CreateTime = types.FlexTime{Time: now}
	notice.UpdateTime = types.FlexTime{Time: now}
	if err := h.DB.Create(&notice).Error; err != nil {
		response.Fail(c, "创建失败")
		return
	}
	response.Created(c)
}

func (h *NoticeHandler) Update(c *gin.Context) {
	var notice basemodel.SysNotice
	if c.ShouldBindJSON(&notice) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	notice.UpdateBy = middleware.GetUserName(c)
	// 租户过滤防跨租户改（对齐 NestJS addOrUpdate findById 校验）
	res := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysNotice{})).Where("notice_id = ?", notice.NoticeID).Updates(map[string]interface{}{
		"notice_title":   notice.NoticeTitle,
		"notice_type":    notice.NoticeType,
		"notice_content": notice.NoticeContent,
		"status":         notice.Status,
		"remark":         notice.Remark,
		"update_by":      notice.UpdateBy,
		"update_time":    time.Now().UTC(),
	})
	if res.Error != nil {
		response.Fail(c, "更新失败")
		return
	}
	// 影响 0 行时按原条件回查，区分记录已不存在/跨租户与同秒原样提交未变化
	if res.RowsAffected == 0 {
		var count int64
		if err := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysNotice{})).Where("notice_id = ?", notice.NoticeID).Count(&count).Error; err != nil {
			response.Fail(c, "更新失败")
			return
		}
		if count == 0 {
			response.Fail(c, "公告不存在或不属于当前租户")
			return
		}
	}
	response.Ok(c)
}

func (h *NoticeHandler) Delete(c *gin.Context) {
	idsStr := getPathParam(c, noticeIDsParam, legacyNoticeIDParam)
	// 租户过滤防跨租户删（对齐 NestJS NoticeService.delete）
	if err := tenant.ApplyTenant(c, h.DB.Where("notice_id IN (?)", strings.Split(idsStr, ","))).Delete(&basemodel.SysNotice{}).Error; err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

func (h *NoticeHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("noticeId"))
	var notice basemodel.SysNotice
	if err := tenant.ApplyTenant(c, h.DB).Where("notice_id = ?", id).First(&notice).Error; err != nil {
		if err == gorm.ErrRecordNotFound {
			response.Ok(c, nil)
			return
		}
		response.Fail(c, "公告不存在")
		return
	}
	response.Ok(c, notice)
}

