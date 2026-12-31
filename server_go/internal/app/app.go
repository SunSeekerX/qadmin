package app

import (
	"context"
	"fmt"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"runtime"
	"strconv"
	"strings"
	"syscall"
	"time"

	"github.com/gin-gonic/gin"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"

	"server_go/config"
	"server_go/pkg/devdeps"
	"server_go/pkg/jwt"
	"server_go/pkg/logger"
	"server_go/pkg/logger/console"
	rds "server_go/pkg/redis"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

var appLog = logger.Named("App")

type App struct {
	Engine        *gin.Engine
	DB            *gorm.DB
	shutdownHooks []func()
}

func New() *App {
	// 加载配置
	config.Load()
	cfg := config.C

	// 初始化业务时区（logger 和 utils 各自持有 *time.Location，需在使用前从配置注入）
	logger.InitBizTimezone(cfg.App.BizTimezone)
	utils.InitBizTimezone(cfg.App.BizTimezone)

	// 初始化日志
	logger.Init(cfg.Log.Level, cfg.App.Env)
	if runtime.GOOS == "windows" && cfg.App.Env == "development" {
		if log.Writer() == os.Stderr {
			log.SetOutput(console.WindowsWriter(os.Stderr))
		}
		if gin.DefaultWriter == os.Stdout {
			gin.DefaultWriter = console.WindowsWriter(os.Stdout)
		}
		if gin.DefaultErrorWriter == os.Stderr {
			gin.DefaultErrorWriter = console.WindowsWriter(os.Stderr)
		}
	}
	appLog.Infof("config loaded: %s (env=%s)", config.ConfigFileUsed(), cfg.App.Env)

	// 开发环境启动前尽早清理占用端口的旧进程（早于连接 DB/Redis，避免热重载期间新旧进程并发竞争）
	// 先登记本进程 PID 再清理：PID 文件是 killPort 判定「端口占用者是不是本项目自己人」的依据，
	// 下次启动才能认出这一次留下的残留进程（详见 port_cleanup.go 顶部注释）
	if cfg.App.Env == "development" {
		devdeps.Require(console.Writer(os.Stderr, cfg.App.Env), []devdeps.Target{
			devdeps.TCPTarget("MySQL", cfg.DB.Host, cfg.DB.Port),
			devdeps.TCPTarget("Redis", cfg.Redis.Host, cfg.Redis.Port),
		}, devdeps.Hint{
			StartCmd: "pnpm run up",
			SetupCmd: "pnpm run setup",
		})
		if expected := os.Getenv("MANUAL_DEV_PORT"); expected == "" {
			writeDevPidFile()
			killPort(cfg.App.Port)
		} else if expected != strconv.Itoa(cfg.App.Port) {
			panic(fmt.Sprintf("启动期间 app.port 已变更 (%s -> %d)，请按 r 重试", expected, cfg.App.Port))
		}
	}

	// 初始化数据库
	gormCfg := &gorm.Config{
		Logger: logger.NewSlowQueryLogger(5*time.Second, cfg.DB.LogMode),
	}
	db, err := gorm.Open(mysql.Open(cfg.DB.DSN()), gormCfg)
	if err != nil {
		panic(fmt.Sprintf("failed to connect database: %v", err))
	}
	// 全局 Update 回调：请求 body 绑成 map 直传 Updates 时，把时间列的字符串值统一解析成 time.Time
	if err := types.RegisterMapTimeNormalizer(db); err != nil {
		panic(fmt.Sprintf("failed to register map time normalizer: %v", err))
	}
	sqlDB, _ := db.DB()
	sqlDB.SetMaxIdleConns(cfg.DB.MaxIdleConns)
	sqlDB.SetMaxOpenConns(cfg.DB.MaxOpenConns)
	// 连接生命周期: 防 LB/MySQL wait_timeout 掐死空闲连接后取到死连接(driver 返回非 ErrBadConn 错误时 database/sql 不会自动重试)
	sqlDB.SetConnMaxLifetime(30 * time.Minute)
	sqlDB.SetConnMaxIdleTime(10 * time.Minute)
	appLog.Info("database connected")
	checkDbPoolBudget(db, cfg.DB)

	// 初始化 Redis
	rds.Init(cfg.Redis)
	appLog.Info("redis connected")

	// 初始化 JWT
	jwt.Init(cfg.App.JwtSecret)

	// 初始化 Gin
	gin.SetMode(gin.ReleaseMode)
	if cfg.App.GinDebug {
		gin.SetMode(gin.DebugMode)
	}
	engine := gin.New()
	// 关闭尾斜杠/路径修正自动 301，行为对齐 NestJS(Express 不发尾斜杠 301)
	// 否则 /x 与 /x/ 互发 301，叠加浏览器缓存的旧 301 会形成 ERR_TOO_MANY_REDIRECTS 死循环
	engine.RedirectTrailingSlash = false
	engine.RedirectFixedPath = false
	// 对齐 NestJS：错误方法/不存在路由返回 JSON 404（NestJS 返 {code:404, msg:"Cannot GET /xxx"}）
	engine.HandleMethodNotAllowed = true
	engine.NoRoute(func(c *gin.Context) {
		c.JSON(http.StatusNotFound, gin.H{"code": 404, "msg": fmt.Sprintf("Cannot %s %s", c.Request.Method, c.Request.URL.Path)})
	})
	engine.NoMethod(func(c *gin.Context) {
		c.JSON(http.StatusNotFound, gin.H{"code": 404, "msg": fmt.Sprintf("Cannot %s %s", c.Request.Method, c.Request.URL.Path)})
	})
	engine.Use(gin.Recovery())

	// Trust proxy: 只信任 localhost 反代（对齐 NestJS main.ts:41 trust proxy 1）
	engine.SetTrustedProxies([]string{"127.0.0.1", "::1"})
	engine.RemoteIPHeaders = []string{"X-Forwarded-For", "X-Real-Ip"}

	// 请求体限制 50MB（对齐 NestJS main.ts:66-68）
	engine.MaxMultipartMemory = 50 << 20
	engine.Use(bodyLimit(50 << 20))

	a := &App{Engine: engine, DB: db}
	a.setupRoutes()
	return a
}

func (a *App) Run() {
	cfg := config.C
	addr := fmt.Sprintf(":%d", cfg.App.Port)
	srv := &http.Server{Addr: addr, Handler: a.Engine}

	// 先 bind 端口，成功后再打印 Banner
	listener, err := net.Listen("tcp", addr)
	if err != nil {
		panic(fmt.Sprintf("端口绑定失败: %v", err))
	}

	// 启动 Banner（对齐 llysc server_go 多行彩色格式）
	localIP := getLocalIP()
	appPrefix := cfg.App.APIPrefix
	publicPrefix := cfg.Public.GetPublicAPIPrefix()
	acceptedPrefixes := []string{appPrefix}
	if publicPrefix != "" && publicPrefix != appPrefix {
		acceptedPrefixes = append(acceptedPrefixes, publicPrefix)
	}
	stdout := console.Writer(os.Stdout, cfg.App.Env)
	fmt.Fprintf(stdout, "\n     \x1b[36m[Worker 0 / PID %d] App running at:\x1b[0m\n"+
		"     - APP_ENV:  \x1b[32m%s\x1b[0m\n"+
		"     - Locale:   \x1b[32m%s\x1b[0m\n"+
		"     - 业务时区: \x1b[33m%s\x1b[0m\n"+
		"     - 日志模式: \x1b[36m%s\x1b[0m\n"+
		"     - Prefixes: \x1b[32m%s\x1b[0m\n"+
		"     - Local:    \x1b[32mhttp://localhost:%d%s/\x1b[0m\n"+
		"     - Network:  \x1b[32mhttp://%s:%d%s/\x1b[0m\n",
		os.Getpid(), cfg.App.Env, time.Now().String(),
		utils.FormatBizTime(time.Now()),
		logger.LogModeSummary(),
		strings.Join(acceptedPrefixes, ", "),
		cfg.App.Port, appPrefix, localIP, cfg.App.Port, appPrefix,
	)
	if publicPrefix != "" && publicPrefix != appPrefix {
		fmt.Fprintf(stdout, "     - Public:   \x1b[32mhttp://localhost:%d%s/\x1b[0m  |  \x1b[32mhttp://%s:%d%s/\x1b[0m\n",
			cfg.App.Port, publicPrefix, localIP, cfg.App.Port, publicPrefix,
		)
	}
	fmt.Fprintln(stdout)

	go func() {
		if err := srv.Serve(listener); err != nil && err != http.ErrServerClosed {
			panic(err)
		}
	}()

	// 优雅关闭（对齐 NestJS main.ts:163-164）
	quit := make(chan os.Signal, 1)
	signal.Notify(quit, syscall.SIGINT, syscall.SIGTERM)
	<-quit
	appLog.Info("shutting down server...")

	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	if err := srv.Shutdown(ctx); err != nil {
		appLog.Errorf("server shutdown error: %v", err)
	}

	for _, hook := range a.shutdownHooks {
		hook()
	}

	// 清理资源
	sqlDB, _ := a.DB.DB()
	sqlDB.Close()
	rds.Client.Close()
	appLog.Info("server exited")
}

func getLocalIP() string {
	addrs, err := net.InterfaceAddrs()
	if err != nil {
		return "127.0.0.1"
	}
	for _, addr := range addrs {
		if ipnet, ok := addr.(*net.IPNet); ok && !ipnet.IP.IsLoopback() && !ipnet.IP.IsLinkLocalUnicast() && ipnet.IP.To4() != nil {
			return ipnet.IP.String()
		}
	}
	return "127.0.0.1"
}

// 启动自检：本实例连接池满载预算 + 其它后端(NestJS/Rust)预留 vs MySQL max_connections（三后端共享同一库）
// Go 保持单实例，以单 worker 成员身份参与跨端 DB 池预算自检，不做 PM2 式多进程同构 [人工决策-2026-06-04 15:29:38]
// 仅 SHOW VARIABLES 只读查询，超额只 warn 不阻塞启动；查询失败打全堆栈后继续启动
func checkDbPoolBudget(db *gorm.DB, dbCfg config.DBConfig) {
	var row struct {
		Variable string `gorm:"column:Variable_name"`
		Value    string `gorm:"column:Value"`
	}
	if err := db.Raw("SHOW VARIABLES LIKE 'max_connections'").Scan(&row).Error; err != nil {
		appLog.Errorf("[DB连接池] 自检失败: %v", err)
		return
	}
	maxConnections, err := strconv.Atoi(row.Value)
	if err != nil {
		appLog.Errorf("[DB连接池] 自检失败: 无法解析 max_connections=%q: %v", row.Value, err)
		return
	}
	// Go 单池满载 = MaxOpenConns；跨后端总额 = 本实例 + NestJS/Rust 预留，三后端共享同一 MySQL 必须按总额判断
	crossBackendTotal := dbCfg.MaxOpenConns + dbCfg.PeerReservedConns
	if crossBackendTotal > maxConnections {
		appLog.Warnf("[DB连接池] 本实例满载 %d + 其它后端(NestJS/Rust)预留 %d = %d 超过 MySQL max_connections=%d，三后端共享同一库会打爆。请调高 max_connections 或下调 max_open_conns/peer_reserved_conns",
			dbCfg.MaxOpenConns, dbCfg.PeerReservedConns, crossBackendTotal, maxConnections)
	} else {
		appLog.Infof("[DB连接池] 跨后端总预算 %d(本实例 %d + 预留 %d) / max_connections=%d",
			crossBackendTotal, dbCfg.MaxOpenConns, dbCfg.PeerReservedConns, maxConnections)
	}
}

// bodyLimit 请求体大小限制中间件
func bodyLimit(maxBytes int64) gin.HandlerFunc {
	return func(c *gin.Context) {
		c.Request.Body = http.MaxBytesReader(c.Writer, c.Request.Body, maxBytes)
		c.Next()
	}
}
