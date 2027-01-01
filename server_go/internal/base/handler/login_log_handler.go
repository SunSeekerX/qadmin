package handler

import (
	"strconv"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	basemodel "server_go/internal/base/model"
	"server_go/pkg/response"
	"server_go/pkg/utils"
)

// ========== LoginLogHandler ==========

type LoginLogHandler struct{ DB *gorm.DB }

func NewLoginLogHandler(db *gorm.DB) *LoginLogHandler { return &LoginLogHandler{DB: db} }

var loginLogSortWhitelist = map[string]string{
	"infoId": "info_id", "userName": "user_name", "ipaddr": "ipaddr",
	"loginTime": "login_time", "status": "status", "riskScore": "risk_score",
}

func (h *LoginLogHandler) List(c *gin.Context) {
	var list []basemodel.SysLoginLog
	var total int64
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	q := h.DB.Model(&basemodel.SysLoginLog{})
	if name := c.Query("userName"); name != "" {
		q = q.Where("user_name LIKE ?", "%"+name+"%")
	}
	if ipaddr := c.Query("ipaddr"); ipaddr != "" {
		q = q.Where("ipaddr LIKE ?", "%"+ipaddr+"%")
	}
	if status := c.Query("status"); status != "" {
		q = q.Where("status = ?", status)
	}
	if b, ok := utils.BizBeginToUtc(c.Query("params[beginTime]")); ok {
		q = q.Where("login_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(c.Query("params[endTime]")); ok {
		q = q.Where("login_time < ?", e)
	}
	if err := q.Count(&total).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	hasSort := false
	if col := c.Query("orderByColumn"); col != "" {
		if dbCol, ok := loginLogSortWhitelist[col]; ok {
			dir := "ASC"
			if c.Query("isAsc") == "descending" {
				dir = "DESC"
			}
			q = q.Order(dbCol + " " + dir)
			hasSort = true
		}
	}
	if !hasSort {
		q = q.Order("info_id DESC")
	}
	if err := q.Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, list, total)
}

func (h *LoginLogHandler) Delete(c *gin.Context) {
	ids := getPathParam(c, "logininforIds", "infoIds")
	if err := h.DB.Where("info_id IN (?)", ids).Delete(&basemodel.SysLoginLog{}).Error; err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

func (h *LoginLogHandler) Clean(c *gin.Context) {
	if err := h.DB.Where("1 = 1").Delete(&basemodel.SysLoginLog{}).Error; err != nil {
		response.Fail(c, "清空失败")
		return
	}
	response.Ok(c)
}

func (h *LoginLogHandler) Unlock(c *gin.Context) {
	response.OkMsg(c, "解锁成功")
}

func (h *LoginLogHandler) Export(c *gin.Context) {
	var list []basemodel.SysLoginLog
	query := h.DB.Model(&basemodel.SysLoginLog{})
	if userName := c.PostForm("userName"); userName != "" {
		query = query.Where("user_name LIKE ?", "%"+userName+"%")
	}
	if ipaddr := c.PostForm("ipaddr"); ipaddr != "" {
		query = query.Where("ipaddr LIKE ?", "%"+ipaddr+"%")
	}
	if status := c.PostForm("status"); status != "" {
		query = query.Where("status = ?", status)
	}
	if b, ok := utils.BizBeginToUtc(c.PostForm("params[beginTime]")); ok {
		query = query.Where("login_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(c.PostForm("params[endTime]")); ok {
		query = query.Where("login_time < ?", e)
	}
	if err := query.Order("info_id DESC").Limit(10000).Find(&list).Error; err != nil {
		response.Fail(c, "导出失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(list))
	for _, item := range list {
		rows = append(rows, map[string]interface{}{
			"infoId":        item.InfoID,
			"userName":      item.UserName,
			"ipaddr":        item.IPAddr,
			"loginLocation": item.LoginLoc,
			"browser":       item.Browser,
			"os":            item.OS,
			"status":        item.Status,
			"msg":           item.Msg,
			"loginTime":     item.LoginTime,
			"riskScore":     item.RiskScore,
			"riskDetail":    item.RiskDetail,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "infoId", label: "访问编号"},
		{key: "userName", label: "用户名称"},
		{key: "ipaddr", label: "地址"},
		{key: "loginLocation", label: "登录地点"},
		{key: "browser", label: "浏览器"},
		{key: "os", label: "操作系统"},
		{key: "status", label: "登录状态"},
		{key: "msg", label: "描述"},
		{key: "loginTime", label: "访问时间"},
		{key: "riskScore", label: "风险评分"},
		{key: "riskDetail", label: "风险详情"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "logininfor.xlsx", content)
}
