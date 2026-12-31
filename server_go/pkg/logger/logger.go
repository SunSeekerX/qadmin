package logger

import (
	"fmt"
	"os"
	"regexp"
	"sync"
	"time"

	"go.uber.org/zap"
	"go.uber.org/zap/zapcore"

	"server_go/config"
	"server_go/pkg/logger/console"
)

// bizZone 日志时间戳显示用业务时区（不改服务器 TZ=UTC，数据仍按 UTC 处理，仅日志可读性）
// 通过 InitBizTimezone 从 config.biz_timezone 初始化，默认 Asia/Shanghai (UTC+8)
var bizZone = time.FixedZone("UTC+8", 8*3600)

// InitBizTimezone 根据 IANA 时区名初始化业务时区（由 main 在 config.Load 之后调用）
func InitBizTimezone(tzName string) {
	if tzName == "" {
		return
	}
	loc, err := time.LoadLocation(tzName)
	if err != nil {
		stderrBootstrapf("logger", "无法加载时区 %s: %v，回退 UTC+8", tzName, err)
		return
	}
	bizZone = loc
}

// bizTimeEncoder zap 时间编码器：UTC 时间转业务时区输出（含偏移，仍可被 ELK/Loki 解析）
func bizTimeEncoder(t time.Time, enc zapcore.PrimitiveArrayEncoder) {
	enc.AppendString(t.In(bizZone).Format("2006-01-02T15:04:05.000-07:00"))
}

var L *zap.SugaredLogger
var currentLevel = zap.NewAtomicLevelAt(zapcore.InfoLevel)

const DebugLevel = zapcore.DebugLevel

func IsDebugEnabled() bool { return currentLevel.Enabled(zapcore.DebugLevel) }

func Init(level string, env string) {
	zapLevel := parseLevel(level)
	currentLevel.SetLevel(zapLevel)
	SetDev(env != "production" && env != "")

	var z *zap.Logger
	if env == "production" || env == "" {
		z = prodLogger(zapLevel)
	} else {
		z = devLogger(zapLevel, env)
	}
	L = z.Sugar()
}

// LazyLogger 延迟初始化的 named logger，避免包级变量在 Init() 前求值导致 nil deref
type LazyLogger struct {
	name         string
	once         sync.Once
	inner        *zap.SugaredLogger
	noStackOnce  sync.Once
	noStackInner *zap.SugaredLogger
}

func (l *LazyLogger) resolve() *zap.SugaredLogger {
	l.once.Do(func() { l.inner = L.Named(l.name) })
	return l.inner
}

func (l *LazyLogger) resolveNoStack() *zap.SugaredLogger {
	l.noStackOnce.Do(func() {
		l.noStackInner = l.resolve().Desugar().WithOptions(zap.AddStacktrace(zapcore.FatalLevel + 1)).Sugar()
	})
	return l.noStackInner
}

func (l *LazyLogger) Info(args ...interface{})                          { l.resolve().Info(args...) }
func (l *LazyLogger) Infof(t string, args ...interface{})               { l.resolve().Infof(t, args...) }
func (l *LazyLogger) Infow(msg string, kv ...interface{})               { l.resolve().Infow(msg, kv...) }
func (l *LazyLogger) Warn(args ...interface{})                          { l.resolve().Warn(args...) }
func (l *LazyLogger) Warnf(t string, args ...interface{})               { l.resolve().Warnf(t, args...) }
func (l *LazyLogger) Warnw(msg string, kv ...interface{})               { l.resolve().Warnw(msg, kv...) }
func (l *LazyLogger) Error(args ...interface{})                         { l.resolve().Error(args...) }
func (l *LazyLogger) Errorf(t string, args ...interface{})              { l.resolve().Errorf(t, args...) }
func (l *LazyLogger) ErrorNoStack(args ...interface{})                  { l.resolveNoStack().Error(args...) }
func (l *LazyLogger) Debugf(t string, args ...interface{})              { l.resolve().Debugf(t, args...) }
func (l *LazyLogger) Debug(args ...interface{})                         { l.resolve().Debug(args...) }

func Named(name string) *LazyLogger {
	return &LazyLogger{name: name}
}

func parseLevel(level string) zapcore.Level {
	switch level {
	case "debug":
		return zapcore.DebugLevel
	case "warn":
		return zapcore.WarnLevel
	case "error":
		return zapcore.ErrorLevel
	default:
		return zapcore.InfoLevel
	}
}

func Bootstrapf(ctx string, level string, format string, args ...interface{}) {
	msg := fmt.Sprintf(format, args...)
	t := time.Now().In(bizZone).Format("2006/01/02 15:04:05")
	stream := os.Stdout
	if level == " WARN" || level == "ERROR" || level == "FATAL" {
		stream = os.Stderr
	}
	fmt.Fprintf(console.Writer(stream, config.C.App.Env), "[Go] %d  - %s  %s [%s] %s\n", os.Getpid(), t, level, ctx, msg)
}

func stderrBootstrapf(ctx string, format string, args ...interface{}) {
	Bootstrapf(ctx, "ERROR", format, args...)
}

// devLogger: NestJS 风格彩色输出 + stdout/stderr 分流，并按需分级落盘 shared/logs/go/（对齐 NestJS dev:log）
func devLogger(level zapcore.Level, env string) *zap.Logger {
	enc := newNestEncoder()
	stdout := zapcore.AddSync(console.Writer(os.Stdout, env))
	stderr := zapcore.AddSync(console.Writer(os.Stderr, env))

	// INFO 及以下 -> stdout
	stdoutCore := zapcore.NewCore(enc, stdout,
		zap.LevelEnablerFunc(func(l zapcore.Level) bool { return l >= level && l < zapcore.WarnLevel }))

	// WARN 及以上 -> stderr
	stderrCore := zapcore.NewCore(enc, stderr,
		zap.LevelEnablerFunc(func(l zapcore.Level) bool { return l >= zapcore.WarnLevel }))

	cores := []zapcore.Core{stdoutCore, stderrCore}
	cores = append(cores, devLogFileCores(enc, level)...)

	core := zapcore.NewTee(cores...)
	return zap.New(core, zap.AddStacktrace(zapcore.ErrorLevel), zap.ErrorOutput(stderr))
}

// devLogFileCores 按需分级落盘：DEV_LOG=1 才开，每级别独占一个文件（shared/logs/go/{debug,info,warn,error}.log）
// cwd 为 server_go（air 运行 ./tmp/server.exe），落到三套后端共用的 server_data/shared/logs/go，启动截断，ANSI 剥离后写入，等价 NestJS dev:log
func devLogFileCores(enc zapcore.Encoder, minLevel zapcore.Level) []zapcore.Core {
	if v := os.Getenv("DEV_LOG"); v != "1" && v != "true" {
		return nil
	}
	logDir := "../server_data/shared/logs/go"
	if err := os.MkdirAll(logDir, 0777); err != nil {
		stderrBootstrapf("dev_log", "mkdir %s failed: %v", logDir, err)
		return nil
	}
	stamp := time.Now().In(bizZone).Format("2006-01-02T15:04:05.000-07:00")
	// error.log 收 error 及以上(含 fatal/panic)，其余级别各自独占
	specs := []struct {
		file  string
		match func(zapcore.Level) bool
	}{
		{logDir + "/debug.log", func(l zapcore.Level) bool { return l == zapcore.DebugLevel }},
		{logDir + "/info.log", func(l zapcore.Level) bool { return l == zapcore.InfoLevel }},
		{logDir + "/warn.log", func(l zapcore.Level) bool { return l == zapcore.WarnLevel }},
		{logDir + "/error.log", func(l zapcore.Level) bool { return l >= zapcore.ErrorLevel }},
	}
	cores := make([]zapcore.Core, 0, len(specs))
	for _, spec := range specs {
		file, err := os.OpenFile(spec.file, os.O_CREATE|os.O_TRUNC|os.O_WRONLY, 0666)
		if err != nil {
			stderrBootstrapf("dev_log", "open %s failed: %v", spec.file, err)
			continue
		}
		file.WriteString("[dev_log] session_start " + stamp + "\n")
		match := spec.match
		enabler := zap.LevelEnablerFunc(func(l zapcore.Level) bool { return l >= minLevel && match(l) })
		cores = append(cores, zapcore.NewCore(enc, ansiStripSyncer{zapcore.AddSync(file)}, enabler))
	}
	return cores
}

var ansiRe = regexp.MustCompile(`\x1b\[[0-9;]*m`)

// ansiStripSyncer 写入前剥离 ANSI 颜色码（zap 每条 entry 一次 Write，颜色序列不跨 Write 截断）
type ansiStripSyncer struct{ inner zapcore.WriteSyncer }

func (s ansiStripSyncer) Write(p []byte) (int, error) {
	if _, err := s.inner.Write(ansiRe.ReplaceAll(p, nil)); err != nil {
		return 0, err
	}
	return len(p), nil
}

func (s ansiStripSyncer) Sync() error { return s.inner.Sync() }

// prodLogger: 与 dev 同款 Nest 风格文本行（SetDev(false) 已关颜色），格式对齐 llysc + stdout/stderr 分流；落盘轮转由容器 entrypoint 负责
func prodLogger(level zapcore.Level) *zap.Logger {
	enc := newNestEncoder()

	stdoutCore := zapcore.NewCore(enc, zapcore.AddSync(os.Stdout),
		zap.LevelEnablerFunc(func(l zapcore.Level) bool { return l >= level && l < zapcore.WarnLevel }))

	stderrCore := zapcore.NewCore(enc, zapcore.AddSync(os.Stderr),
		zap.LevelEnablerFunc(func(l zapcore.Level) bool { return l >= zapcore.WarnLevel }))

	core := zapcore.NewTee(stdoutCore, stderrCore)
	return zap.New(core, zap.AddStacktrace(zapcore.ErrorLevel))
}
