package logger

import "fmt"

// ANSI 颜色常量
const (
	ansiReset   = "\x1b[0m"
	ansiBold    = "\x1b[1m"
	ansiDim     = "\x1b[2m"
	ansiRed     = "\x1b[31m"
	ansiGreen   = "\x1b[32m"
	ansiYellow  = "\x1b[33m"
	ansiCyan    = "\x1b[36m"
	ansiMagenta = "\x1b[35m"
	ansiWhite   = "\x1b[37m"
	ansiBlue    = "\x1b[34m"
	ansiGray    = "\x1b[90m"
)

var isDev bool

func SetDev(dev bool) { isDev = dev }

func colorize(color, s string) string {
	if !isDev {
		return s
	}
	return color + s + ansiReset
}

func bold(s string) string      { return colorize(ansiBold, s) }
func dim(s string) string       { return colorize(ansiGray, s) }
func red(s string) string       { return colorize(ansiRed, s) }
func green(s string) string     { return colorize(ansiGreen, s) }
func yellow(s string) string    { return colorize(ansiYellow, s) }
func cyan(s string) string      { return colorize(ansiCyan, s) }
func magenta(s string) string   { return colorize(ansiMagenta, s) }
func blue(s string) string      { return colorize(ansiBlue, s) }
func white(s string) string     { return colorize(ansiWhite, s) }
func boldCyan(s string) string  { return colorize(ansiBold+ansiCyan, s) }
func boldBlue(s string) string  { return colorize(ansiBold+ansiBlue, s) }
func boldGreen(s string) string { return colorize(ansiBold+ansiGreen, s) }

func ColorMethod(method string) string {
	if !isDev {
		return method
	}
	switch method {
	case "GET", "HEAD":
		return green(method)
	case "POST":
		return yellow(method)
	case "PUT":
		return cyan(method)
	case "DELETE":
		return red(method)
	case "PATCH":
		return magenta(method)
	default:
		return method
	}
}

func ColorStatus(status int) string {
	s := fmt.Sprintf("%d", status)
	if !isDev {
		return s
	}
	if status >= 500 {
		return red(s)
	}
	if status >= 400 {
		return yellow(s)
	}
	if status >= 300 {
		return cyan(s)
	}
	return green(s)
}

func ColorDuration(ms int64) string {
	s := fmt.Sprintf("%dms", ms)
	if !isDev {
		return s
	}
	if ms > 1000 {
		return red(s)
	}
	if ms > 200 {
		return yellow(s)
	}
	return green(s)
}

func ColorHeader(key, value string) string {
	if !isDev {
		return key + ": " + value
	}
	return cyan(key) + ": " + value
}
