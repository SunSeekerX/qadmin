package app

import (
	"fmt"
	"net/http"
	"net/http/pprof"
	"runtime/debug"
	"time"

	"github.com/gin-gonic/gin"

	"server_go/config"
	"server_go/internal/base"
	"server_go/internal/base/middleware"
	"server_go/internal/base/observability"
	"server_go/internal/base/tenant"
	"server_go/internal/base/websocket"
	"server_go/internal/biz/isay"
	"server_go/internal/biz/nav"
	proxyHandler "server_go/internal/biz/proxy_pool/handler"
	proxySvcPkg "server_go/internal/biz/proxy_pool/service"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/reqtrace"
	"server_go/pkg/response"
	"server_go/pkg/uploadguard"
)

func (a *App) setupRoutes() {
	// 请求 trace 必须最先挂：它要覆盖 CORS 预检拒绝、限流拒绝、404、鉴权失败——
	// 那几类恰是报障高发区，挂在业务 handler 里就正好漏掉它们。
	// 与 NestJS main.ts 的 requestTraceMiddleware 同为「最前一个中间件」，两端一致
	a.Engine.Use(reqtrace.Middleware())
	a.Engine.Use(observability.AccessLogMiddleware())

	a.Engine.Use(middleware.CORS())

	// i18n 语言协商：置于业务路由前，按 Accept-Language + env 开关建立请求语言上下文（对齐 NestJS I18nMiddleware）
	a.Engine.Use(middleware.I18n())

	// 全局限流: 120 req/60s
	a.Engine.Use(middleware.Throttle(120, 60))

	// 请求日志
	a.Engine.Use(middleware.LogInterceptor())

	// 内层 Recovery: handler panic 时先于 LogInterceptor 的 defer 执行，写 500 状态码，
	// 使 LogInterceptor 能读到正确的状态码。外层 Recovery 在 app.go 保护全局中间件。
	a.Engine.Use(gin.CustomRecovery(func(c *gin.Context, recovered any) {
		c.Set(response.FailureKey, response.FailureDiagnostic{Message: fmt.Sprintf("panic: %v", recovered), Stack: string(debug.Stack()), BusinessCode: 500})
		c.AbortWithStatus(500)
	}))

	// 演示环境守卫：is_demo_env=true 时拦截非 GET 写操作（login/logout 除外），对齐 NestJS 全局 DemoEnvironmentGuard
	a.Engine.Use(middleware.DemoEnvGuard())

	// 静态文件服务: 上传目录挂载到 /upload，强制安全响应头（nosniff + sandbox CSP + 非图片附件下载）
	uploadPath := config.C.App.UploadPath
	if uploadPath == "" {
		uploadPath = "uploads"
	}
	uploadGroup := a.Engine.Group("/upload")
	uploadGroup.Use(uploadguard.StaticSecurityHeaders())
	uploadGroup.Static("/", uploadPath)

	// 健康检查
	a.Engine.GET("/", func(c *gin.Context) {
		c.JSON(http.StatusOK, gin.H{
			"code": http.StatusOK,
			"msg":  "Ok",
			"data": gin.H{
				"serverTime": time.Now().UTC().Format("2006-01-02T15:04:05.000Z"),
			},
		})
	})

	api := a.Engine.Group(config.C.App.APIPrefix)
	// 多租户上下文中间件：置于 api 路由组最外层（覆盖登录等公开路由及全部认证路由）
	api.Use(tenant.Middleware())

	// /api/ 根路径健康检查
	api.GET("/", func(c *gin.Context) {
		c.JSON(http.StatusOK, gin.H{
			"code": http.StatusOK,
			"msg":  "Ok",
			"data": gin.H{
				"code": http.StatusOK,
				"msg":  "Ok",
				"data": gin.H{
					"serverTime": time.Now().UTC().Format("2006-01-02T15:04:05.000Z"),
				},
			},
		})
	})

	// ========== pprof 性能分析端点（需 admin JWT 鉴权） ==========
	// 仅超管：pprof 暴露运行时内部状态且 profile/trace 高开销，锁 admin 角色（对齐 NestJS 诊断端点 @RequiresRoles('admin')）
	pprofGroup := a.Engine.Group("/debug/pprof", middleware.JWTAuth(a.DB), middleware.RequiresRoles([]string{"admin"}, "OR"))
	pprofGroup.GET("/", gin.WrapF(pprof.Index))
	pprofGroup.GET("/cmdline", gin.WrapF(pprof.Cmdline))
	pprofGroup.GET("/profile", gin.WrapF(pprof.Profile))
	pprofGroup.GET("/symbol", gin.WrapF(pprof.Symbol))
	pprofGroup.POST("/symbol", gin.WrapF(pprof.Symbol))
	pprofGroup.GET("/trace", gin.WrapF(pprof.Trace))
	pprofGroup.GET("/allocs", gin.WrapH(pprof.Handler("allocs")))
	pprofGroup.GET("/block", gin.WrapH(pprof.Handler("block")))
	pprofGroup.GET("/goroutine", gin.WrapH(pprof.Handler("goroutine")))
	pprofGroup.GET("/heap", gin.WrapH(pprof.Handler("heap")))
	pprofGroup.GET("/mutex", gin.WrapH(pprof.Handler("mutex")))
	pprofGroup.GET("/threadcreate", gin.WrapH(pprof.Handler("threadcreate")))

	// ========== WebSocket（根路径 /ws，和 NestJS 及共享前端保持一致） ==========
	websocket.RegisterRoutes(a.Engine.Group(""), config.C.App.WebsocketEnable, a.DB)

	// ========== 系统管理基础路由 ==========
	authGroup, baseShutdown, _ := base.RegisterRoutes(api, a.DB)
	if baseShutdown != nil {
		a.shutdownHooks = append(a.shutdownHooks, baseShutdown)
	}

	// ========== 业务模块路由 ==========
	nav.RegisterRoutes(api, authGroup, a.DB)
	isay.RegisterRoutes(api, authGroup, a.DB)

	// ========== 代理池管理 ==========
	proxyPoolSvc := proxySvcPkg.NewProxyPoolService(a.DB)
	proxyHealthSvc := proxySvcPkg.NewProxyHealthService(a.DB, proxyPoolSvc)
	proxyRuntimeSvc := proxySvcPkg.NewProxyRuntimeService(a.DB, rds.Client, proxyPoolSvc)
	proxyRuntimeSvc.Init()
	proxyPoolSvc.SetRuntimeService(proxyRuntimeSvc)
	proxyHealthSvc.SetRuntimeService(proxyRuntimeSvc)
	if err := proxyHealthSvc.ReloadConfig(); err != nil {
		logger.L.Errorf("[ProxyHealth] 启动加载健康检查配置失败: %v", err)
	}
	proxyRuntimeSvc.OnConfigChanged(func() {
		if err := proxyHealthSvc.ReloadConfig(); err != nil {
			logger.L.Errorf("[ProxyHealth] 配置变更后刷新健康检查配置失败: %v", err)
		}
	})
	proxyStressSvc := proxySvcPkg.NewProxyStressService(a.DB)
	proxyH := proxyHandler.NewProxyHandler(proxyPoolSvc, proxyHealthSvc, proxyRuntimeSvc, proxyStressSvc)
	// ClickHouse 统计：DSN 为空时降级为关闭，弱依赖（[人工决策-2026-06-20 17:26:57]）
	proxyStatsCH := proxySvcPkg.NewProxyStatsChService(config.C.ClickHouse.DSN)
	proxyH.StatsCH = proxyStatsCH
	proxyRuntimeSvc.SetStatsChService(proxyStatsCH)
	proxyH.RegisterPublicRoutes(api)
	proxyH.RegisterRoutes(authGroup)

	// 代理池定时任务驱动（qadmin Go 无 CronManager，用 ticker 自驱；disable_cron 时不启动）
	if !config.C.App.DisableCron {
		pc := newProxyCron(proxyRuntimeSvc, proxyHealthSvc)
		pc.Start()
		a.shutdownHooks = append(a.shutdownHooks, func() {
			pc.Stop()
			proxyRuntimeSvc.Stop()
		})
	} else {
		// cron 关闭时仍需在停机时停掉 runtime 的 Pub/Sub 订阅
		a.shutdownHooks = append(a.shutdownHooks, proxyRuntimeSvc.Stop)
	}
}
