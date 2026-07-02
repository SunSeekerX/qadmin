package handler

import (
	"bytes"
	"crypto/rand"
	"encoding/hex"
	"net/http"
	"runtime"
	"runtime/pprof"
	"strconv"
	"sync"
	"time"

	"github.com/gin-gonic/gin"

	"server_go/config"
	basemodel "server_go/internal/base/model"
	svc "server_go/internal/base/service"
	"server_go/internal/base/middleware"
	"server_go/pkg/response"
	"server_go/pkg/types"
)

const diagKeyConfig = "mon_diag_api_key"

type DiagnosticsHandler struct {
	MonitorSvc *svc.MonitorService
	ConfigSvc  *svc.ConfigService
}

func NewDiagnosticsHandler(monitorSvc *svc.MonitorService, configSvc *svc.ConfigService) *DiagnosticsHandler {
	return &DiagnosticsHandler{MonitorSvc: monitorSvc, ConfigSvc: configSvc}
}

func (h *DiagnosticsHandler) Realtime(c *gin.Context) {
	response.Ok(c, h.MonitorSvc.GetRealtimeStats())
}

func (h *DiagnosticsHandler) Report(c *gin.Context) {
	response.Ok(c, h.MonitorSvc.GetAiReport())
}

func (h *DiagnosticsHandler) GetDiagKey(c *gin.Context) {
	key, err := h.ConfigSvc.GetByKey(diagKeyConfig)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, map[string]interface{}{"key": key})
}

func (h *DiagnosticsHandler) RegenerateDiagKey(c *gin.Context) {
	keyBytes := make([]byte, 24)
	if _, err := rand.Read(keyBytes); err != nil {
		response.Fail(c, "生成诊断 Key 失败")
		return
	}
	key := "diag_" + hex.EncodeToString(keyBytes)
	operator := middleware.GetUserName(c)
	now := time.Now().UTC()

	var existing basemodel.SysConfig
	err := h.ConfigSvc.DB.Where("config_key = ?", diagKeyConfig).First(&existing).Error
	if err == nil {
		existing.ConfigValue = key
		existing.UpdateBy = operator
		existing.UpdateTime = types.FlexTime{Time: now}
		if err := h.ConfigSvc.Update(&existing); err != nil {
			response.Fail(c, err.Error())
			return
		}
	} else {
		cfg := &basemodel.SysConfig{
			ConfigName:  "AI 诊断接口访问 Key",
			ConfigKey:   diagKeyConfig,
			ConfigValue: key,
			ConfigType:  "Y",
		}
		cfg.CreateBy = operator
		cfg.UpdateBy = operator
		cfg.Remark = "持有者可免登录访问 /api/monitor/diag/*"
		if err := h.ConfigSvc.Create(cfg); err != nil {
			response.Fail(c, err.Error())
			return
		}
	}

	response.Ok(c, map[string]interface{}{"key": key})
}

func (h *DiagnosticsHandler) DiagIndex(c *gin.Context) {
	if !h.assertDiagKey(c) {
		return
	}
	prefix := config.C.App.APIPrefix
	c.JSON(http.StatusOK, map[string]interface{}{
		"service": "qadmin 系统性能诊断接口（Go worker 进程内视角）",
		"usage":   "所有端点都在请求头带 X-Diag-Key:<诊断Key>。多 worker 部署下请求随机落在某个 worker，响应中的 workerId 标识来源，重复请求可覆盖其他 worker",
		"endpoints": []map[string]string{
			{"path": prefix + "/monitor/diag/report", "desc": "综合诊断报告(JSON)：实时 CPU、进程指标、MySQL/Redis 状态、慢查询摘要。排查问题先看这个"},
			{"path": prefix + "/monitor/diag/realtime", "desc": "1 秒窗口实测：真实 CPU%、内存、运行时长。Go 无事件循环，eventLoopUtilization 固定为 null"},
		},
	})
}

func (h *DiagnosticsHandler) DiagRealtime(c *gin.Context) {
	if !h.assertDiagKey(c) {
		return
	}
	c.JSON(http.StatusOK, h.MonitorSvc.GetRealtimeStats())
}

func (h *DiagnosticsHandler) DiagReport(c *gin.Context) {
	if !h.assertDiagKey(c) {
		return
	}
	c.JSON(http.StatusOK, h.MonitorSvc.GetAiReport())
}

// cpuProfileMu 防止并发采样
var cpuProfileMu sync.Mutex

// CpuProfile GET /monitor/diagnostics/cpu-profile — Go pprof CPU 采样（对齐 NestJS V8 profiler 同语义）
func (h *DiagnosticsHandler) CpuProfile(c *gin.Context) {
	seconds, _ := strconv.Atoi(c.DefaultQuery("seconds", "10"))
	if seconds < 1 {
		seconds = 1
	}
	if seconds > 60 {
		seconds = 60
	}

	if !cpuProfileMu.TryLock() {
		response.Fail(c, "已有 CPU 采样进行中，请稍后再试")
		return
	}
	defer cpuProfileMu.Unlock()

	var buf bytes.Buffer
	if err := pprof.StartCPUProfile(&buf); err != nil {
		response.Fail(c, "启动 CPU 采样失败: "+err.Error())
		return
	}
	time.Sleep(time.Duration(seconds) * time.Second)
	pprof.StopCPUProfile()

	response.Ok(c, map[string]interface{}{
		"workerId":    h.MonitorSvc.GetWorkerID(),
		"pid":         0,
		"seconds":     seconds,
		"totalMs":     seconds * 1000,
		"goroutines":  runtime.NumGoroutine(),
		"profileSize": buf.Len(),
		"note":        "Go pprof CPU profile 已采样完成；原始 profile 数据可通过 go tool pprof 分析",
	})
}

func (h *DiagnosticsHandler) assertDiagKey(c *gin.Context) bool {
	if !config.C.App.MonDiagPublicEnabled {
		response.FailStatus(c, http.StatusNotFound, 404, "接口不存在")
		c.Abort()
		return false
	}
	expected, err := h.ConfigSvc.GetByKey(diagKeyConfig)
	if err != nil || expected == "" {
		response.Unauthorized(c, "诊断 Key 无效或未配置")
		return false
	}
	if c.GetHeader("X-Diag-Key") != expected {
		response.Unauthorized(c, "诊断 Key 无效或未配置")
		return false
	}
	return true
}
