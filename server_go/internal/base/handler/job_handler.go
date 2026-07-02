package handler

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/middleware"
	basemodel "server_go/internal/base/model"
	svc "server_go/internal/base/service"
	"server_go/pkg/response"
)

// JobHandler 定时任务管理（对齐 NestJS JobController）
type JobHandler struct{ Svc *svc.JobService }

func NewJobHandler(s *svc.JobService) *JobHandler { return &JobHandler{Svc: s} }

func parseIDList(raw string) []int {
	var ids []int
	for _, part := range strings.Split(raw, ",") {
		if id, err := strconv.Atoi(strings.TrimSpace(part)); err == nil && id > 0 {
			ids = append(ids, id)
		}
	}
	return ids
}

// List GET /monitor/job/list
func (h *JobHandler) List(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	rows, total, err := h.Svc.JobList(svc.NewJobListOpts(c.Query("jobName"), c.Query("jobGroup"), c.Query("status"), pageNum, pageSize))
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

// GetByID GET /monitor/job/:jobId
func (h *JobHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("jobId"))
	job, err := h.Svc.OneJob(id)
	if err != nil {
		response.Fail(c, "任务不存在")
		return
	}
	response.Ok(c, job)
}

// Create POST /monitor/job
func (h *JobHandler) Create(c *gin.Context) {
	var job basemodel.MonJob
	if c.ShouldBindJSON(&job) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	operator := middleware.GetUserName(c)
	job.CreateBy = operator
	job.UpdateBy = operator
	if err := h.Svc.AddJob(&job); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

// Update PUT /monitor/job
func (h *JobHandler) Update(c *gin.Context) {
	var job basemodel.MonJob
	if c.ShouldBindJSON(&job) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	job.UpdateBy = middleware.GetUserName(c)
	if err := h.Svc.UpdateJob(&job); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// Run PUT /monitor/job/run 立即执行一次
func (h *JobHandler) Run(c *gin.Context) {
	var req struct {
		JobGroup string `json:"jobGroup"`
		JobID    int    `json:"jobId"`
	}
	if c.ShouldBindJSON(&req) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	job, err := h.Svc.OneJob(req.JobID)
	if err != nil {
		response.Fail(c, "任务不存在")
		return
	}
	if err := h.Svc.Once(*job); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// ChangeStatus PUT /monitor/job/changeStatus
func (h *JobHandler) ChangeStatus(c *gin.Context) {
	var req struct {
		JobID  int    `json:"jobId"`
		Status string `json:"status"`
	}
	if c.ShouldBindJSON(&req) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.ChangeStatus(req.JobID, req.Status, middleware.GetUserName(c)); err != nil {
		response.Fail(c, "更新失败")
		return
	}
	response.Ok(c)
}

// Delete DELETE /monitor/job/:jobIds
func (h *JobHandler) Delete(c *gin.Context) {
	if err := h.Svc.DeleteJob(parseIDList(c.Param("jobIds"))); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

// Export POST /monitor/job/export
func (h *JobHandler) Export(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultPostForm("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultPostForm("pageSize", "10000"))
	rows, _, err := h.Svc.JobList(svc.NewJobListOpts(c.PostForm("jobName"), c.PostForm("jobGroup"), c.PostForm("status"), pageNum, pageSize))
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	data := make([]map[string]interface{}, 0, len(rows))
	for _, j := range rows {
		data = append(data, map[string]interface{}{
			"jobName":        j.JobName,
			"jobGroup":       j.JobGroup,
			"invokeTarget":   j.InvokeTarget,
			"cronExpression": j.CronExpression,
			"misfirePolicy":  j.MisfirePolicy,
			"status":         j.Status,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "jobName", label: "任务名称"},
		{key: "jobGroup", label: "任务组名"},
		{key: "invokeTarget", label: "调用目标字符串"},
		{key: "cronExpression", label: "cron执行表达式"},
		{key: "misfirePolicy", label: "计划执行错误策略"},
		{key: "status", label: "状态"},
	}, data)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "job.xlsx", content)
}

// LogList GET /monitor/jobLog/list
func (h *JobHandler) LogList(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	rows, total, err := h.Svc.JobLogList(svc.NewJobLogListOpts(c.Query("jobName"), c.Query("jobGroup"), c.Query("status"), c.Query("params[beginTime]"), c.Query("params[endTime]"), pageNum, pageSize))
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

// CleanLog DELETE /monitor/jobLog/clean
func (h *JobHandler) CleanLog(c *gin.Context) {
	if err := h.Svc.CleanJobLog(); err != nil {
		response.Fail(c, "清空失败")
		return
	}
	response.Ok(c)
}

// DeleteLog DELETE /monitor/jobLog/:jobLogIds
func (h *JobHandler) DeleteLog(c *gin.Context) {
	if err := h.Svc.DeleteJobLog(parseIDList(c.Param("jobLogIds"))); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

// ExportLog POST /monitor/jobLog/export
func (h *JobHandler) ExportLog(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultPostForm("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultPostForm("pageSize", "10000"))
	rows, _, err := h.Svc.JobLogList(svc.NewJobLogListOpts(c.PostForm("jobName"), c.PostForm("jobGroup"), c.PostForm("status"), c.PostForm("params[beginTime]"), c.PostForm("params[endTime]"), pageNum, pageSize))
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	data := make([]map[string]interface{}, 0, len(rows))
	for _, l := range rows {
		data = append(data, map[string]interface{}{
			"jobName":       l.JobName,
			"jobGroup":      l.JobGroup,
			"invokeTarget":  l.InvokeTarget,
			"jobMessage":    l.JobMessage,
			"status":        l.Status,
			"exceptionInfo": l.ExceptionInfo,
			"createTime":    l.CreateTime,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "jobName", label: "任务名称"},
		{key: "jobGroup", label: "任务组名"},
		{key: "invokeTarget", label: "调用目标字符串"},
		{key: "jobMessage", label: "日志信息"},
		{key: "status", label: "执行状态"},
		{key: "exceptionInfo", label: "异常信息"},
		{key: "createTime", label: "创建时间"},
	}, data)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "job_log.xlsx", content)
}
