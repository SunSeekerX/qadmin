package base

import (
	"time"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/config"
	"server_go/internal/base/apilog"
	"server_go/internal/base/file"
	"server_go/internal/base/gen"
	handler "server_go/internal/base/handler"
	"server_go/internal/base/mail"
	"server_go/internal/base/middleware"
	basemodel "server_go/internal/base/model"
	"server_go/internal/base/notify"
	"server_go/internal/base/observability"
	"server_go/internal/base/sensitiveword"
	svc "server_go/internal/base/service"
	"server_go/internal/base/sms"
	"server_go/internal/base/social"
	"server_go/internal/base/tenant"
	rds "server_go/pkg/redis"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

// RegisterRoutes 注册系统管理基础路由，返回 auth 路由组和 shutdown hook。
func RegisterRoutes(api *gin.RouterGroup, db *gorm.DB) (*gin.RouterGroup, func(), *svc.MonitorService) {
	// 权限声明辅助函数
	perm := func(p string) gin.HandlerFunc {
		return middleware.RequiresPermissions([]string{p}, "OR")
	}
	permOr := func(ps ...string) gin.HandlerFunc {
		return middleware.RequiresPermissions(ps, "OR")
	}
	// 操作日志辅助函数（businessType 对齐 NestJS decorators.ts:53: "2"=新增 "3"=修改 "4"=删除 "5"=授权 "6"=导出 "7"=导入 "8"=强退 "9"=清空）
	opLog := func(title, businessType string) gin.HandlerFunc {
		return middleware.OperationLog(db, title, businessType)
	}
	// 防重复提交（5 秒间隔）
	noRepeat := middleware.RepeatSubmit(5)

	// 初始化 service
	authSvc := svc.NewAuthService(db)
	middleware.ReloadPermissionsFn = authSvc.ReloadPermissionCache
	menuSvc := svc.NewMenuService(db)
	userSvc := svc.NewUserService(db)
	deptSvc := svc.NewDeptService(db)
	deptSvc.UserSvc = userSvc
	roleSvc := svc.NewRoleService(db)
	roleSvc.SetUserService(userSvc)
	roleSvc.DeptSvc = deptSvc
	dictSvc := svc.NewDictService(db)
	configSvc := svc.NewConfigService(db)
	uiPrefSvc := svc.NewUiPrefService(db)

	monitorSvc := svc.NewMonitorService(db, rds.Client, config.C.ClickHouse.DSN)
	goMemoryH := &handler.GoMemoryHandler{Service: monitorSvc.GoMemory}
	chH := &handler.ClickHouseHandler{Service: svc.NewClickHouseService(monitorSvc.ClickHouseDB(), config.C.ClickHouse.DSN)}
	databaseSvc := svc.NewDatabaseService(db)
	onlineSvc := svc.NewOnlineService(rds.Client)
	jobSvc := svc.NewJobService(db, rds.Client)

	// 初始化 handler
	authH := handler.NewAuthHandler(authSvc, menuSvc)
	userH := handler.NewUserHandler(userSvc)
	userH.ConfigSvc = configSvc
	userH.UiPrefSvc = uiPrefSvc
	roleH := handler.NewRoleHandler(roleSvc)
	menuH := handler.NewMenuHandler(menuSvc)
	monitorH := handler.NewMonitorHandler(monitorSvc, databaseSvc, onlineSvc)
	jobH := handler.NewJobHandler(jobSvc)

	deptH := handler.NewDeptHandler(deptSvc)
	dictH := handler.NewDictHandler(dictSvc)
	configH := handler.NewConfigHandler(configSvc)
	postH := handler.NewPostHandler(db)
	noticeH := handler.NewNoticeHandler(db)
	operLogH := handler.NewOperLogHandler(db)
	loginLogH := handler.NewLoginLogHandler(db)
	uploadH := handler.NewUploadHandler()
	i18nH := handler.NewI18nHandler()
	diagH := handler.NewDiagnosticsHandler(monitorSvc, configSvc)

	// ========== 多租户 ==========
	tenantPkgSvc := tenant.NewPackageService(db)
	tenantSvc := tenant.NewTenantService(db, tenantPkgSvc)
	// 建租户时在新租户号下建管理员角色+用户（回调注入，tenant_id 显式落库）
	tenantSvc.Deps = tenant.TenantDeps{
		CreateTenantAdmin:    makeCreateTenantAdmin(db),
		UpdateTenantRoleMenu: makeUpdateTenantRoleMenu(db),
	}
	tenantH := tenant.NewTenantHandler(tenantSvc, tenantPkgSvc)

	// mon_job 调度的租户遍历由基础租户模块提供（tenantScope='1' 用）。
	jobSvc.TenantIDList = tenantSvc.GetTenantIDList
	jobSvc.TenantEnabled = tenant.IsEnabled
	// 角色菜单越权校验 + 菜单树租户裁剪：注入租户套餐允许菜单查询（对齐 NestJS assertMenusInTenantPackage / treeselect 裁剪）
	roleH.AllowedMenuIDsFn = tenantSvc.GetTenantAllowedMenuIDs
	menuH.AllowedMenuIDsFn = tenantSvc.GetTenantAllowedMenuIDs

	// ========== 公开路由 ==========
	api.POST("/login", middleware.Public(), authH.Login)
	// 公开注册入口已下线：不再暴露 /register 直接创建 sys_user（防外网自助开后台账号，对齐 NestJS 注册走租户流程）
	api.GET("/captchaImage", middleware.Public(), authH.CaptchaImage)
	api.GET("/check-captcha-required", middleware.Public(), authH.CheckCaptchaRequired)
	api.GET("/monitor/diag/index", middleware.Public(), diagH.DiagIndex)
	api.GET("/monitor/diag/realtime", middleware.Public(), diagH.DiagRealtime)
	api.GET("/monitor/diag/report", middleware.Public(), diagH.DiagReport)
	api.GET("/monitor/diag/cpu-profile", middleware.Public(), diagH.DiagCpuProfile)

	// logout 公开路由（对齐 NestJS @Public()：有 token 就删，没 token 也返回成功）
	api.POST("/logout", middleware.Public(), authH.Logout)

	// i18n 文案接口（公开），对齐 NestJS I18nController
	api.GET("/system/i18n/langs", middleware.Public(), i18nH.Langs)
	api.GET("/system/i18n/catalog/:lang", middleware.Public(), i18nH.Catalog)
	api.GET("/system/i18n/t", middleware.Public(), i18nH.Translate)

	// ========== 需要认证的路由 ==========
	auth := api.Group("")
	auth.Use(middleware.JWTAuth(db))
	// 租户安全 Guard：JWTAuth 之后，校验/回填租户号（多租户关闭时为 no-op）
	auth.Use(tenant.SecurityGuard(tenantSvc))
	apiLogSvc := apilog.NewApiLogService(db)
	// Legacy log queries remain available; new collection writes only the monitor tables.
	{
		auth.GET("/getInfo", authH.GetInfo)
		auth.POST("/session/heartbeat", authH.SessionHeartbeat)
		auth.GET("/getRouters", authH.GetRouters)

		// ========== 用户管理 ==========
		sysUser := auth.Group("/system/user")
		{
			sysUser.GET("/list", perm("system:user:query"), middleware.DataScope("dept", "user"), userH.List)
			sysUser.GET("", permOr("system:user:add", "system:user:edit"), userH.GetPostAndRole)
			sysUser.GET("/profile", userH.GetProfile)
			sysUser.PUT("/profile", noRepeat, opLog("个人信息", "3"), userH.UpdateProfile)
			sysUser.PUT("/profile/updatePwd", noRepeat, opLog("个人信息", "3"), userH.UpdatePwd)
			sysUser.POST("/profile/avatar", noRepeat, userH.UploadAvatar)
			sysUser.GET("/pref/pagination", userH.PaginationPref)
			sysUser.PUT("/pref/pagination", userH.UpdatePaginationPref)
			sysUser.POST("/export", perm("system:user:export"), middleware.DataScope("dept", "user"), noRepeat, opLog("用户管理", "6"), userH.Export)
			sysUser.POST("/importTemplate", perm("system:user:import"), noRepeat, userH.ImportTemplate)
			sysUser.POST("/importData", perm("system:user:import"), noRepeat, userH.ImportData)
			sysUser.GET("/authRole/:userId", perm("system:user:edit"), userH.GetAuthRole)
			sysUser.PUT("/authRole", perm("system:user:edit"), noRepeat, opLog("用户管理", "5"), userH.UpdateAuthRole)
			sysUser.GET("/:userId", perm("system:user:query"), middleware.DataScope("dept", "user"), userH.GetUserInfoByID)
			sysUser.POST("", perm("system:user:add"), noRepeat, opLog("用户管理", "2"), userH.Create)
			sysUser.PUT("", perm("system:user:edit"), noRepeat, opLog("用户管理", "3"), userH.Update)
			sysUser.DELETE("/:userIds", perm("system:user:remove"), opLog("用户管理", "4"), userH.Delete)
			sysUser.PUT("/resetPwd", perm("system:user:resetPwd"), noRepeat, opLog("用户管理", "3"), userH.ResetPwd)
			sysUser.PUT("/changeStatus", perm("system:user:edit"), noRepeat, opLog("用户管理", "3"), userH.ChangeStatus)
		}

		// ========== 角色管理 ==========
		sysRole := auth.Group("/system/role")
		{
			sysRole.GET("/list", perm("system:role:query"), roleH.List)
			sysRole.GET("/deptTree/:roleId", perm("system:role:query"), deptH.DeptTreeByRole)
			sysRole.PUT("/dataScope", perm("system:role:edit"), noRepeat, opLog("角色管理", "5"), roleH.DataScope)
			sysRole.PUT("/changeStatus", perm("system:role:edit"), noRepeat, opLog("角色管理", "3"), roleH.ChangeStatus)
			sysRole.GET("/authUser/allocatedList", perm("system:role:query"), roleH.AllocatedList)
			sysRole.GET("/authUser/unallocatedList", perm("system:role:query"), roleH.UnallocatedList)
			sysRole.PUT("/authUser/cancel", perm("system:role:edit"), noRepeat, opLog("角色管理", "5"), roleH.CancelAuthUser)
			sysRole.PUT("/authUser/cancelAll", perm("system:role:edit"), noRepeat, opLog("角色管理", "5"), roleH.CancelAllAuthUser)
			sysRole.PUT("/authUser/selectAll", perm("system:role:edit"), opLog("角色管理", "5"), roleH.SelectAllAuthUser)
			sysRole.POST("/export", perm("system:role:export"), noRepeat, opLog("角色管理", "6"), roleH.Export)
			sysRole.GET("/:roleId", perm("system:role:query"), roleH.GetByID)
			sysRole.POST("", perm("system:role:add"), noRepeat, opLog("角色管理", "2"), roleH.Create)
			sysRole.PUT("", perm("system:role:edit"), noRepeat, opLog("角色管理", "3"), roleH.Update)
			sysRole.DELETE("/:roleIds", perm("system:role:remove"), opLog("角色管理", "4"), roleH.Delete)
		}

		// ========== 菜单管理 ==========
		sysMenu := auth.Group("/system/menu")
		{
			sysMenu.GET("/list", perm("system:menu:query"), menuH.List)
			sysMenu.GET("/list/exclude/:menuId", perm("system:menu:query"), menuH.ListExclude)
			sysMenu.GET("/treeselect", perm("system:menu:query"), menuH.Treeselect)
			sysMenu.GET("/roleMenuTreeselect/:roleId", perm("system:menu:query"), menuH.RoleMenuTreeselect)
			sysMenu.GET("/:menuId", perm("system:menu:query"), menuH.GetByID)
			sysMenu.POST("", perm("system:menu:add"), noRepeat, opLog("菜单管理", "2"), menuH.Create)
			sysMenu.PUT("", perm("system:menu:edit"), noRepeat, opLog("菜单管理", "3"), menuH.Update)
			sysMenu.DELETE("/:menuId", perm("system:menu:remove"), opLog("菜单管理", "4"), menuH.Delete)
		}

		// ========== 部门管理 ==========
		sysDept := auth.Group("/system/dept")
		{
			sysDept.GET("/list", perm("system:dept:query"), deptH.List)
			sysDept.GET("/treeselect", perm("system:dept:query"), middleware.DataScope("dept", "user"), deptH.Treeselect)
			sysDept.GET("/list/exclude/:deptId", perm("system:dept:query"), deptH.ListExclude)
			sysDept.GET("/roleDeptTreeselect/:roleId", perm("system:dept:query"), deptH.DeptTreeByRole)
			sysDept.GET("/:deptId", perm("system:dept:query"), deptH.GetByID)
			sysDept.POST("", perm("system:dept:add"), noRepeat, opLog("部门管理", "2"), deptH.Create)
			sysDept.PUT("", perm("system:dept:edit"), noRepeat, opLog("部门管理", "3"), deptH.Update)
			sysDept.DELETE("/:deptId", perm("system:dept:remove"), opLog("部门管理", "4"), deptH.Delete)
		}

		// ========== 字典管理 ==========
		sysDict := auth.Group("/system/dict")
		{
			sysDict.GET("/type/list", perm("system:dict:query"), dictH.ListTypes)
			sysDict.GET("/type/optionselect", perm("system:dict:query"), dictH.OptionSelectTypes)
			sysDict.DELETE("/type/refreshCache", perm("system:dict:remove"), dictH.RefreshDictCache)
			sysDict.GET("/type/:typeId", perm("system:dict:query"), dictH.GetTypeByID)
			sysDict.POST("/type/export", perm("system:dict:export"), noRepeat, opLog("字典类型", "6"), dictH.ExportTypes)
			sysDict.POST("/type", perm("system:dict:add"), noRepeat, opLog("字典类型", "2"), dictH.CreateType)
			sysDict.PUT("/type", perm("system:dict:edit"), noRepeat, opLog("字典类型", "3"), dictH.UpdateType)
			sysDict.DELETE("/type/:typeIds", perm("system:dict:remove"), opLog("字典类型", "4"), dictH.DeleteTypes)
			sysDict.GET("/data/list", perm("system:dict:query"), dictH.ListData)
			sysDict.GET("/data/type/:dictType", perm("system:dict:query"), dictH.ListDataByType)
			sysDict.GET("/data/:dictCode", perm("system:dict:query"), dictH.GetDataByCode)
			sysDict.POST("/data/export", perm("system:dict:export"), noRepeat, opLog("字典数据", "6"), dictH.ExportData)
			sysDict.POST("/data", perm("system:dict:add"), noRepeat, opLog("字典数据", "2"), dictH.CreateData)
			sysDict.PUT("/data", perm("system:dict:edit"), noRepeat, opLog("字典数据", "3"), dictH.UpdateData)
			sysDict.DELETE("/data/:dictDatas", perm("system:dict:remove"), opLog("字典数据", "4"), dictH.DeleteData)
		}

		// ========== 系统配置 ==========
		sysConfig := auth.Group("/system/config")
		{
			sysConfig.GET("/list", perm("system:config:query"), configH.List)
			sysConfig.GET("/configKey/:configKey", perm("system:config:query"), configH.GetByKey)
			sysConfig.DELETE("/refreshCache", perm("system:config:remove"), opLog("参数设置", "9"), configH.RefreshConfigCache)
			sysConfig.GET("/:configId", perm("system:config:query"), configH.GetByID)
			sysConfig.POST("/export", perm("system:config:export"), noRepeat, opLog("参数设置", "6"), configH.Export)
			sysConfig.POST("", perm("system:config:add"), noRepeat, opLog("参数设置", "2"), configH.Create)
			sysConfig.PUT("", perm("system:config:edit"), noRepeat, opLog("参数设置", "3"), configH.Update)
			sysConfig.DELETE("/:configIds", perm("system:config:remove"), opLog("参数设置", "4"), configH.DeleteConfigs)
		}

		// ========== 岗位管理 ==========
		sysPost := auth.Group("/system/post")
		{
			sysPost.GET("/list", perm("system:post:query"), postH.List)
			sysPost.GET("/:postId", perm("system:post:query"), postH.GetByID)
			sysPost.POST("/export", perm("system:post:export"), noRepeat, opLog("岗位管理", "6"), postH.Export)
			sysPost.POST("", perm("system:post:add"), noRepeat, opLog("岗位管理", "2"), postH.Create)
			sysPost.PUT("", perm("system:post:edit"), noRepeat, opLog("岗位管理", "3"), postH.Update)
			sysPost.DELETE("/:postIds", perm("system:post:remove"), opLog("岗位管理", "4"), postH.Delete)
		}

		// ========== 通知公告 ==========
		sysNotice := auth.Group("/system/notice")
		{
			sysNotice.GET("/list", perm("system:notice:query"), noticeH.List)
			sysNotice.GET("/:noticeId", perm("system:notice:query"), noticeH.GetByID)
			sysNotice.POST("", perm("system:notice:add"), noRepeat, opLog("通知公告", "2"), noticeH.Create)
			sysNotice.PUT("", perm("system:notice:edit"), noRepeat, opLog("通知公告", "3"), noticeH.Update)
			sysNotice.DELETE("/:noticeIds", perm("system:notice:remove"), opLog("通知公告", "4"), noticeH.Delete)
		}

		// ========== 文件上传（需认证+权限） ==========
		auth.POST("/common/upload", perm("common:upload:upload"), uploadH.Upload)
		auth.POST("/common/uploads", perm("common:upload:upload"), uploadH.Uploads)

		// ========== 监控 ==========
		diagAdmin := middleware.RequiresRoles([]string{"admin"}, "OR")
		auth.GET("/monitor/go_memory/config", diagAdmin, goMemoryH.GetConfig)
		auth.PUT("/monitor/go_memory/config", diagAdmin, opLog("Go 内存软上限", "3"), goMemoryH.SaveConfig)
		auth.GET("/monitor/dashboard", perm("monitor:dashboard:query"), monitorH.Dashboard)
		auth.GET("/monitor/dashboard/stream", perm("monitor:dashboard:query"), monitorH.DashboardStream)
		auth.GET("/monitor/server", perm("monitor:server:query"), monitorH.Server)
		auth.GET("/monitor/diagnostics/workers", perm("monitor:diagnostics:list"), diagAdmin, diagH.Workers)
		auth.GET("/monitor/diagnostics/report", perm("monitor:diagnostics:list"), diagAdmin, diagH.Report)
		auth.GET("/monitor/diagnostics/realtime", perm("monitor:diagnostics:list"), diagAdmin, diagH.Realtime)
		auth.GET("/monitor/diagnostics/diag-key", perm("monitor:diagnostics:list"), diagAdmin, diagH.GetDiagKey)
		auth.POST("/monitor/diagnostics/diag-key/regenerate", perm("monitor:diagnostics:list"), diagAdmin, diagH.RegenerateDiagKey)
		auth.GET("/monitor/diagnostics/cpu-profile", perm("monitor:diagnostics:list"), diagAdmin, diagH.CpuProfile)
		auth.GET("/monitor/cache", perm("monitor:cache:list"), monitorH.CacheOverview)
		auth.GET("/monitor/cache/getNames", perm("monitor:cache:list"), monitorH.CacheNames)
		auth.GET("/monitor/cache/getKeys/:cacheName", perm("monitor:cache:list"), monitorH.CacheKeys)
		auth.GET("/monitor/cache/getValue/:cacheName/*cacheKey", perm("monitor:cache:list"), monitorH.CacheValue)
		auth.DELETE("/monitor/cache/clearCacheName/:cacheName", perm("monitor:cache:remove"), monitorH.ClearCacheName)
		auth.DELETE("/monitor/cache/clearCacheKey/*cacheKey", perm("monitor:cache:remove"), monitorH.ClearCacheKey)
		auth.DELETE("/monitor/cache/clearCacheAll", perm("monitor:cache:remove"), monitorH.ClearCacheAll)
		// 数据库行浏览=全库读(含凭据表)，锁超管(对齐 NestJS/Rust #8)；聚合资源指标仍走 monitor:resource:list
		dbBrowseAdmin := middleware.RequiresRoles([]string{"admin"}, "OR")
		auth.GET("/monitor/database/tables", dbBrowseAdmin, monitorH.ListTables)
		auth.GET("/monitor/database/schema-diff", dbBrowseAdmin, monitorH.SchemaDiff)
		auth.GET("/monitor/database/columns/:tableName", dbBrowseAdmin, monitorH.GetColumns)
		auth.GET("/monitor/database/indexes/:tableName", dbBrowseAdmin, monitorH.GetIndexes)
		auth.GET("/monitor/database/data/:tableName", dbBrowseAdmin, monitorH.GetTableData)
		auth.GET("/monitor/database/create-sql/:tableName", dbBrowseAdmin, monitorH.GetCreateSQL)
		ch := auth.Group("/monitor/clickhouse")
		ch.GET("/tables", perm("monitor:clickhouse:list"), chH.Tables)
		ch.GET("/columns/:tableName", perm("monitor:clickhouse:list"), chH.Columns)
		ch.GET("/data/:tableName", perm("monitor:clickhouse:list"), chH.Data)
		ch.GET("/create-sql/:tableName", perm("monitor:clickhouse:list"), chH.CreateSQL)
		ch.GET("/ddl-content", perm("monitor:clickhouse:list"), chH.DdlContent)
		ch.GET("/schema-snapshot", perm("monitor:clickhouse:list"), chH.Snapshot)
		ch.GET("/schema-diff", perm("monitor:clickhouse:list"), chH.Diff)
		ch.POST("/execute-ddl", perm("monitor:clickhouse:ddl"), chH.Execute)
		auth.GET("/monitor/resource/table-sizes", perm("monitor:resource:list"), monitorH.GetTableSizes)
		auth.GET("/monitor/resource/table-sizes/trend", perm("monitor:resource:list"), monitorH.GetTableSizeTrend)
		auth.GET("/monitor/resource/redis-memory", perm("monitor:resource:list"), monitorH.GetRedisMemory)
		auth.GET("/monitor/resource/redis-memory/history", perm("monitor:resource:list"), monitorH.GetRedisMemoryHistory)
		auth.GET("/monitor/worker/list", perm("monitor:resource:list"), monitorH.GetWorkerList)
		auth.GET("/monitor/worker/metrics", perm("monitor:resource:list"), monitorH.GetWorkerMetrics)
		auth.GET("/monitor/dashboard/worker-stream", perm("monitor:resource:list"), monitorH.WorkerStream)
		auth.GET("/monitor/worker/trends", perm("monitor:resource:list"), monitorH.GetWorkerTrends)
		auth.GET("/monitor/online/list", perm("monitor:online:query"), monitorH.ListOnline)
		auth.DELETE("/monitor/online/:tokenKey", perm("monitor:online:forceLogout"), opLog("在线用户", "8"), monitorH.ForceLogout)

		// 操作日志
		auth.GET("/monitor/operlog/list", perm("monitor:operlog:query"), operLogH.List)
		auth.POST("/monitor/operlog/export", perm("monitor:operlog:export"), noRepeat, opLog("操作日志", "6"), operLogH.Export)
		auth.DELETE("/monitor/operlog/:operLogIds", perm("monitor:operlog:remove"), opLog("操作日志", "4"), operLogH.Delete)
		auth.DELETE("/monitor/operlog/clean", perm("monitor:operlog:remove"), opLog("操作日志", "9"), operLogH.Clean)

		// 登录日志
		auth.GET("/monitor/logininfor/list", perm("monitor:logininfor:query"), loginLogH.List)
		auth.POST("/monitor/logininfor/export", perm("monitor:logininfor:export"), noRepeat, opLog("登录日志", "6"), loginLogH.Export)
		auth.DELETE("/monitor/logininfor/clean", perm("monitor:logininfor:remove"), opLog("登录日志", "9"), loginLogH.Clean)
		auth.GET("/monitor/logininfor/unlock/:userName", perm("monitor:logininfor:remove"), loginLogH.Unlock)
		auth.DELETE("/monitor/logininfor/:logininforIds", perm("monitor:logininfor:remove"), opLog("登录日志", "4"), loginLogH.Delete)

		// 定时任务（对齐 NestJS JobController）
		auth.POST("/monitor/job", perm("monitor:job:add"), noRepeat, opLog("定时任务", "2"), jobH.Create)
		auth.GET("/monitor/job/list", perm("monitor:job:query"), jobH.List)
		auth.PUT("/monitor/job/run", perm("monitor:job:edit"), noRepeat, jobH.Run)
		auth.PUT("/monitor/job/changeStatus", perm("monitor:job:changeStatus"), noRepeat, opLog("定时任务", "3"), jobH.ChangeStatus)
		auth.POST("/monitor/job/export", perm("monitor:job:export"), noRepeat, opLog("定时任务", "6"), jobH.Export)
		auth.GET("/monitor/job/:jobId", perm("monitor:job:query"), jobH.GetByID)
		auth.PUT("/monitor/job", perm("monitor:job:edit"), noRepeat, opLog("定时任务", "3"), jobH.Update)
		auth.DELETE("/monitor/job/:jobIds", perm("monitor:job:remove"), opLog("定时任务", "4"), jobH.Delete)
		auth.GET("/monitor/jobLog/list", perm("monitor:job:query"), jobH.LogList)
		auth.DELETE("/monitor/jobLog/clean", perm("monitor:job:remove"), jobH.CleanLog)
		auth.POST("/monitor/jobLog/export", perm("monitor:job:export"), noRepeat, opLog("定时任务", "6"), jobH.ExportLog)
		auth.DELETE("/monitor/jobLog/:jobLogIds", perm("monitor:job:remove"), opLog("定时任务", "4"), jobH.DeleteLog)
	}

	// ========== 多租户路由（公开下拉 + 平台超管 CRUD）==========
	tenant.RegisterRoutes(api, auth, tenantH, tenantSvc, perm)

	// ========== 代码生成 ==========
	gen.RegisterRoutes(auth, db, perm)

	// ========== 敏感词 ==========
	sensitiveword.RegisterRoutes(auth, db, perm)

	// ========== 邮件 ==========
	mail.RegisterRoutes(auth, db, perm)

	// ========== API 日志 ==========
	apilog.RegisterRoutesWith(auth, apiLogSvc, perm)

	// ========== 站内信 ==========
	notify.RegisterRoutes(auth, db, perm)

	// ========== 社交登录 ==========
	social.RegisterRoutes(api, auth, db, perm, func(userID int, ip, userAgent string) (string, error) {
		res, err := authSvc.IssueTokenForUser(userID, ip, userAgent)
		if err != nil {
			return "", err
		}
		return res.Token, nil
	})

	// ========== 短信 ==========
	sms.RegisterRoutes(auth, db, perm)

	// ========== 文件管理 ==========
	file.RegisterRoutes(auth, db, perm)

	// WebSocket 不在此注册：ws 挂服务根 /ws（不带 api 前缀），统一由 internal/app/router.go 注册一次。
	// 曾在此对 api 组重复注册一次（即 /api-go/ws）——nginx/vite 的 /ws-go 只反代到服务根 /ws，
	// 那条路由无人可达，但 RegisterRoutes 内的 events.OnNotify 无去重，两次注册会让同一条站内信
	// 被同进程消费两次、前端收到重复推送。[人工决策-2026-08-07 11:12:33]

	// ========== 定时任务驱动（disable_cron 时不启动；与代理池 cron 一致用 ticker 自驱）==========
	// mon_job：DB 驱动调度器，分钟桶分布式锁，跨后端恰好执行一次
	// systemCron：内置固定任务（api 日志清理 / 资源采集），锁 key 用 CronTrackerLock 对齐 NestJS trackWithLock
	stops := []func(){observability.RegisterRoutes(api, auth, db, rds.Client, monitorSvc.ClickHouseDB()), observability.RegisterFrontendRoutes(api, auth, db, monitorSvc.ClickHouseDB()), monitorSvc.DeregisterWorker}
	if !config.C.App.DisableCron {
		jobSvc.Start()
		sysCron := newSystemCron(rds.Client, apiLogSvc, monitorSvc)
		sysCron.Start()
		stops = append(stops, jobSvc.Stop, sysCron.Stop)
	}

	shutdown := func() {
		monitorH.StopDashboardStream()
		for _, stop := range stops {
			stop()
		}
	}
	return auth, shutdown, monitorSvc
}

// makeCreateTenantAdmin 返回建租户管理员的回调：在指定租户号下建 tenant_admin 角色+管理员用户，返回用户 ID
// 对齐 NestJS createTenant 的第 2 步；tenant_id 显式落库（租户隔离列）
func makeCreateTenantAdmin(db *gorm.DB) func(tenantID int, username, password, createBy string, menuIDs []int) (int, error) {
	return func(tenantID int, username, password, createBy string, menuIDs []int) (int, error) {
		var userID int
		err := db.Transaction(func(tx *gorm.DB) error {
			now := time.Now().UTC()
			role := basemodel.SysRole{
				RoleName:          "租户管理员",
				RoleKey:           "tenant_admin", // 非 admin：避免登录态 *:*:* 全局旁路，权限限定本租户套餐菜单
				RoleSort:          0,
				DataScope:         "1",
				MenuCheckStrictly: true,
				DeptCheckStrictly: true,
				Status:            "0",
				DelFlag:           "0",
				TenantID:          tenantID,
			}
			role.CreateBy, role.UpdateBy = createBy, createBy
			role.CreateTime = types.FlexTime{Time: now}
			role.UpdateTime = types.FlexTime{Time: now}
			if err := tx.Create(&role).Error; err != nil {
				return err
			}
			for _, mid := range menuIDs {
				if err := tx.Exec("INSERT INTO sys_role_menu (role_id, menu_id) VALUES (?, ?)", role.RoleID, mid).Error; err != nil {
					return err
				}
			}
			salt := ""
			hashed, err := utils.HashBcrypt(password)
			if err != nil {
				return err
			}
			user := basemodel.SysUser{
				UserName: username,
				NickName: username,
				Password: hashed,
				Salt:     salt,
				Status:   "0",
				DelFlag:  "0",
				TenantID: tenantID,
			}
			user.CreateBy, user.UpdateBy = createBy, createBy
			user.CreateTime = types.FlexTime{Time: now}
			user.UpdateTime = types.FlexTime{Time: now}
			if err := tx.Create(&user).Error; err != nil {
				return err
			}
			if err := tx.Exec("INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)", user.UserID, role.RoleID).Error; err != nil {
				return err
			}
			userID = user.UserID
			return nil
		})
		return userID, err
	}
}

// makeUpdateTenantRoleMenu 返回套餐菜单变更时级联更新某租户角色权限的回调
// 对齐 NestJS updateTenantRoleMenu：tenant_admin 角色替换为套餐菜单，其他角色取交集
func makeUpdateTenantRoleMenu(db *gorm.DB) func(tenantID int, menuIDs []int) error {
	return func(tenantID int, menuIDs []int) error {
		allowed := make(map[int]bool, len(menuIDs))
		for _, m := range menuIDs {
			allowed[m] = true
		}
		var roles []basemodel.SysRole
		if err := db.Where("tenant_id = ? AND del_flag = '0'", tenantID).Find(&roles).Error; err != nil {
			return err
		}
		return db.Transaction(func(tx *gorm.DB) error {
			for _, role := range roles {
				var newMenus []int
				if role.RoleKey == "tenant_admin" {
					newMenus = menuIDs
				} else {
					// 其他角色：保留与套餐菜单的交集
					var existing []int
					if err := tx.Raw("SELECT menu_id FROM sys_role_menu WHERE role_id = ?", role.RoleID).Scan(&existing).Error; err != nil {
						return err
					}
					for _, m := range existing {
						if allowed[m] {
							newMenus = append(newMenus, m)
						}
					}
				}
				if err := tx.Exec("DELETE FROM sys_role_menu WHERE role_id = ?", role.RoleID).Error; err != nil {
					return err
				}
				for _, m := range newMenus {
					if err := tx.Exec("INSERT INTO sys_role_menu (role_id, menu_id) VALUES (?, ?)", role.RoleID, m).Error; err != nil {
						return err
					}
				}
				if err := tx.Model(&basemodel.SysRole{}).Where("role_id = ?", role.RoleID).
					Update("update_time", time.Now().UTC()).Error; err != nil {
					return err
				}
			}
			return nil
		})
	}
}
