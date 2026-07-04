package logger

import (
	"fmt"
	"math"
	"os"
	"time"

	"go.uber.org/zap/buffer"
	"go.uber.org/zap/zapcore"
)

var pid = os.Getpid()

type nestEncoder struct {
	zapcore.Encoder
	pool buffer.Pool
}

func newNestEncoder() zapcore.Encoder {
	inner := zapcore.NewConsoleEncoder(zapcore.EncoderConfig{
		NameKey:       "logger",
		StacktraceKey: "stacktrace",
		LineEnding:    zapcore.DefaultLineEnding,
	})
	return &nestEncoder{Encoder: inner, pool: buffer.NewPool()}
}

func (e *nestEncoder) Clone() zapcore.Encoder {
	return &nestEncoder{Encoder: e.Encoder.Clone(), pool: e.pool}
}

func (e *nestEncoder) EncodeEntry(entry zapcore.Entry, fields []zapcore.Field) (*buffer.Buffer, error) {
	// [Go] PID  - YYYY/MM/DD HH:mm:ss     LEVEL [Context] message {key=val, ...}（时间格式对齐 llysc）
	buf := e.pool.Get()

	// 前缀: [Go] PID
	buf.AppendString(yellow("[Go]"))
	buf.AppendString(fmt.Sprintf(" %d", pid))

	// 时间
	t := entry.Time
	if t.IsZero() {
		t = time.Now()
	}
	buf.AppendString("  - ")
	buf.AppendString(t.In(bizZone).Format("2006/01/02 15:04:05"))

	// 级别
	buf.AppendString("  ")
	buf.AppendString(padLevel(entry.Level))

	// Context: 从 LoggerName 取
	ctx := entry.LoggerName
	if ctx == "" {
		ctx = "App"
	}
	buf.AppendString(" ")
	buf.AppendString(yellow("[" + ctx + "]"))

	// 消息（按级别上色，对齐 NestJS ConsoleLogger.getColorByLogLevel）
	buf.AppendString(" ")
	buf.AppendString(colorMessage(entry.Level, entry.Message))

	// 结构化字段 (Infow/Warnw/Errorw 的 key-value 对)
	if len(fields) > 0 {
		buf.AppendString(" ")
		buf.AppendByte('{')
		for i, f := range fields {
			if i > 0 {
				buf.AppendString(", ")
			}
			buf.AppendString(cyan(f.Key))
			buf.AppendString("=")
			switch f.Type {
			case zapcore.StringType:
				buf.AppendString(f.String)
			case zapcore.Int64Type, zapcore.Int32Type, zapcore.Int16Type, zapcore.Int8Type:
				buf.AppendString(fmt.Sprintf("%d", f.Integer))
			case zapcore.Float64Type:
				buf.AppendString(fmt.Sprintf("%g", math.Float64frombits(uint64(f.Integer))))
			case zapcore.BoolType:
				if f.Integer == 1 {
					buf.AppendString("true")
				} else {
					buf.AppendString("false")
				}
			case zapcore.ErrorType:
				if f.Interface != nil {
					buf.AppendString(f.Interface.(error).Error())
				}
			default:
				if f.Interface != nil {
					buf.AppendString(fmt.Sprintf("%v", f.Interface))
				} else {
					buf.AppendString(f.String)
				}
			}
		}
		buf.AppendByte('}')
	}

	buf.AppendString("\n")

	// 堆栈
	if entry.Stack != "" {
		buf.AppendString(entry.Stack)
		buf.AppendString("\n")
	}

	return buf, nil
}

func padLevel(level zapcore.Level) string {
	switch level {
	case zapcore.DebugLevel:
		return magenta("DEBUG")
	case zapcore.InfoLevel:
		return green("  LOG")
	case zapcore.WarnLevel:
		return yellow(" WARN")
	case zapcore.ErrorLevel:
		return red("ERROR")
	case zapcore.FatalLevel:
		return bold("FATAL")
	default:
		return level.CapitalString()
	}
}

func colorMessage(level zapcore.Level, msg string) string {
	if !isDev {
		return msg
	}
	switch level {
	case zapcore.DebugLevel:
		return magenta(msg)
	case zapcore.WarnLevel:
		return yellow(msg)
	case zapcore.ErrorLevel:
		return red(msg)
	case zapcore.FatalLevel:
		return bold(msg)
	default:
		return green(msg)
	}
}
