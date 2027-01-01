package handler

import (
	"strconv"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	basemodel "server_go/internal/base/model"
	"server_go/pkg/response"
	"server_go/pkg/utils"
)

// ========== OperLogHandler ==========

type OperLogHandler struct{ DB *gorm.DB }

func NewOperLogHandler(db *gorm.DB) *OperLogHandler { return &OperLogHandler{DB: db} }

var operLogSortWhitelist = map[string]string{
	"operId": "oper_id", "title": "title", "businessType": "business_type",
	"operName": "oper_name", "operTime": "oper_time", "status": "status",
}

func (h *OperLogHandler) List(c *gin.Context) {
	var list []basemodel.SysOperLog
	var total int64
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	q := h.DB.Model(&basemodel.SysOperLog{})
	if title := c.Query("title"); title != "" {
		q = q.Where("title LIKE ?", "%"+title+"%")
	}
	if operName := c.Query("operName"); operName != "" {
		q = q.Where("oper_name LIKE ?", "%"+operName+"%")
	}
	if businessType := c.Query("businessType"); businessType != "" {
		q = q.Where("business_type = ?", businessType)
	}
	if status := c.Query("status"); status != "" {
		q = q.Where("status = ?", status)
	}
	if b, ok := utils.BizBeginToUtc(c.Query("params[beginTime]")); ok {
		q = q.Where("oper_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(c.Query("params[endTime]")); ok {
		q = q.Where("oper_time < ?", e)
	}
	if err := q.Count(&total).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	if col := c.Query("orderByColumn"); col != "" {
		if dbCol, ok := operLogSortWhitelist[col]; ok {
			dir := "ASC"
			if c.Query("isAsc") == "descending" {
				dir = "DESC"
			}
			q = q.Order(dbCol + " " + dir)
		}
	}
	q = q.Order("oper_time DESC")
	if err := q.Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, list, total)
}

func (h *OperLogHandler) Delete(c *gin.Context) {
	ids := getPathParam(c, "operLogIds", "operIds")
	if err := h.DB.Where("oper_id IN (?)", ids).Delete(&basemodel.SysOperLog{}).Error; err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

func (h *OperLogHandler) Clean(c *gin.Context) {
	if err := h.DB.Where("1 = 1").Delete(&basemodel.SysOperLog{}).Error; err != nil {
		response.Fail(c, "清空失败")
		return
	}
	response.Ok(c)
}

func (h *OperLogHandler) Export(c *gin.Context) {
	var list []basemodel.SysOperLog
	query := h.DB.Model(&basemodel.SysOperLog{})
	if title := c.PostForm("title"); title != "" {
		query = query.Where("title LIKE ?", "%"+title+"%")
	}
	if operName := c.PostForm("operName"); operName != "" {
		query = query.Where("oper_name LIKE ?", "%"+operName+"%")
	}
	if businessType := c.PostForm("businessType"); businessType != "" {
		query = query.Where("business_type = ?", businessType)
	}
	if status := c.PostForm("status"); status != "" {
		query = query.Where("status = ?", status)
	}
	if b, ok := utils.BizBeginToUtc(c.PostForm("params[beginTime]")); ok {
		query = query.Where("oper_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(c.PostForm("params[endTime]")); ok {
		query = query.Where("oper_time < ?", e)
	}
	if err := query.Order("oper_id DESC").Limit(10000).Find(&list).Error; err != nil {
		response.Fail(c, "导出失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(list))
	for _, item := range list {
		rows = append(rows, map[string]interface{}{
			"operId":        item.OperID,
			"title":         item.Title,
			"requestMethod": item.RequestMethod,
			"operName":      item.OperName,
			"deptName":      item.DeptName,
			"operIp":        item.OperIP,
			"operLocation":  item.OperLocation,
			"status":        item.Status,
			"errorMsg":      item.ErrorMsg,
			"operTime":      item.OperTime,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "operId", label: "访问编号"},
		{key: "title", label: "系统模块"},
		{key: "requestMethod", label: "请求方式"},
		{key: "operName", label: "操作人员"},
		{key: "deptName", label: "部门名称"},
		{key: "operIp", label: "主机"},
		{key: "operLocation", label: "操作地点"},
		{key: "status", label: "操作状态"},
		{key: "errorMsg", label: "错误消息"},
		{key: "operTime", label: "操作日期"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "operlog.xlsx", content)
}

