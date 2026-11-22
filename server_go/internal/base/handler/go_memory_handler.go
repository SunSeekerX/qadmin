package handler

import (
	"errors"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/middleware"
	svc "server_go/internal/base/service"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
)

var goMemoryLog = logger.Named("GoMemory")

type GoMemoryHandler struct{ Service *svc.GoMemoryService }

func (h *GoMemoryHandler) GetConfig(c *gin.Context) {
	cfg, err := h.Service.GetConfig(c.Request.Context())
	if err != nil {
		goMemoryLog.Errorf("读取 Go 内存配置失败: %+v", err)
		response.Fail(c, "读取 Go 内存配置失败")
		return
	}
	response.Ok(c, cfg)
}

func (h *GoMemoryHandler) SaveConfig(c *gin.Context) {
	var input struct {
		LimitMiB *int64 `json:"limitMiB" binding:"required"`
	}
	if err := c.ShouldBindJSON(&input); err != nil {
		response.FailStatus(c, 400, 400, err.Error())
		return
	}
	if err := svc.ValidateGoMemoryLimit(*input.LimitMiB); err != nil {
		response.FailStatus(c, 400, 400, err.Error())
		return
	}
	cfg := svc.GoMemoryConfig{LimitMiB: *input.LimitMiB}
	if err := h.Service.SaveConfig(c.Request.Context(), cfg, middleware.GetUserName(c)); err != nil {
		goMemoryLog.Errorf("保存 Go 内存配置失败: %+v", err)
		if errors.Is(err, rds.ErrLockNotAcquired) {
			response.FailStatus(c, 409, 409, "其他管理员正在保存,请稍后重试")
		} else {
			response.Fail(c, err.Error())
		}
		return
	}
	response.Ok(c, cfg)
}
