package devdeps

import (
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"os"
	"strconv"
	"strings"
	"sync"
	"time"
)

const DefaultTimeout = 1500 * time.Millisecond

// Target 描述一项待探测的本地开发依赖：Addr 走 TCP 探测，HTTPURL 走 HTTP /ping 探测（二选一）。
type Target struct {
	Name    string
	Addr    string
	HTTPURL string
}

// Failure 记录不可达的依赖项（Target 已剥离凭据）。
type Failure struct {
	Name   string
	Target string
	Err    string
}

// Hint 描述输出给开发者的本地容器启动命令。
type Hint struct {
	StartCmd string
	SetupCmd string
}

// TCPTarget 构造 host:port TCP 探测目标。
func TCPTarget(name, host string, port int) Target {
	return Target{Name: name, Addr: net.JoinHostPort(host, strconv.Itoa(port))}
}

// AddrTarget 构造已有 host:port 地址的 TCP 探测目标。
func AddrTarget(name, addr string) Target {
	return Target{Name: name, Addr: strings.TrimSpace(addr)}
}

// ClickHouseTarget 从 HTTP URL 或 clickhouse:// DSN 构造探测目标并剥离凭据。
// 空串或无法解析的格式返回 ok=false，交由后续真实驱动报错。
func ClickHouseTarget(name, raw string) (Target, bool) {
	raw = strings.TrimSpace(raw)
	if raw == "" {
		return Target{}, false
	}
	u, err := url.Parse(raw)
	if err != nil || u.Host == "" {
		return Target{}, false
	}
	switch strings.ToLower(u.Scheme) {
	case "http", "https":
		return Target{Name: name, HTTPURL: strings.ToLower(u.Scheme) + "://" + u.Host}, true
	case "clickhouse", "tcp":
		addr := u.Host
		if _, _, err := net.SplitHostPort(addr); err != nil {
			addr = net.JoinHostPort(u.Hostname(), "9000")
		}
		return Target{Name: name, Addr: addr}, true
	default:
		return Target{}, false
	}
}

// Probe 并行探测去重后的全部目标可达性，按原输入顺序返回不可达项。
func Probe(targets []Target, timeout time.Duration) []Failure {
	if timeout <= 0 {
		timeout = DefaultTimeout
	}
	unique := make([]Target, 0, len(targets))
	seen := make(map[string]struct{}, len(targets))
	for _, t := range targets {
		var key string
		if t.HTTPURL != "" {
			t.HTTPURL = strings.TrimRight(t.HTTPURL, "/")
			key = "http:" + t.HTTPURL
		} else if t.Addr != "" {
			key = "tcp:" + t.Addr
		} else {
			continue
		}
		if _, dup := seen[key]; dup {
			continue
		}
		seen[key] = struct{}{}
		unique = append(unique, t)
	}
	if len(unique) == 0 {
		return nil
	}

	client := &http.Client{Timeout: timeout}
	results := make([]*Failure, len(unique))
	var wg sync.WaitGroup
	for i, t := range unique {
		wg.Add(1)
		go func(idx int, target Target) {
			defer wg.Done()
			if target.HTTPURL != "" {
				if err := probeHTTP(client, target.HTTPURL+"/ping"); err != nil {
					results[idx] = &Failure{Name: target.Name, Target: target.HTTPURL, Err: err.Error()}
				}
				return
			}
			if err := probeTCP(target.Addr, timeout); err != nil {
				results[idx] = &Failure{Name: target.Name, Target: target.Addr, Err: err.Error()}
			}
		}(i, t)
	}
	wg.Wait()

	var failed []Failure
	for _, r := range results {
		if r != nil {
			failed = append(failed, *r)
		}
	}
	return failed
}

func probeTCP(addr string, timeout time.Duration) error {
	conn, err := net.DialTimeout("tcp", addr, timeout)
	if err != nil {
		return err
	}
	return conn.Close()
}

func probeHTTP(client *http.Client, pingURL string) error {
	resp, err := client.Get(pingURL)
	if err != nil {
		return err
	}
	_ = resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return fmt.Errorf("status=%d", resp.StatusCode)
	}
	return nil
}

// IsLoopback 判断目标地址是否为本机环回（localhost / 127.0.0.0/8 / ::1）。
func IsLoopback(t Target) bool {
	host := ""
	if t.HTTPURL != "" {
		if u, err := url.Parse(t.HTTPURL); err == nil {
			host = u.Hostname()
		}
	} else if t.Addr != "" {
		if h, _, err := net.SplitHostPort(t.Addr); err == nil {
			host = h
		} else {
			host = t.Addr
		}
	}
	host = strings.TrimSpace(strings.ToLower(host))
	if host == "localhost" {
		return true
	}
	ip := net.ParseIP(host)
	return ip != nil && ip.IsLoopback()
}

// LoopbackOnly 仅保留指向本机环回地址的探测目标。
func LoopbackOnly(targets []Target) []Target {
	out := make([]Target, 0, len(targets))
	for _, t := range targets {
		if IsLoopback(t) {
			out = append(out, t)
		}
	}
	return out
}

// FormatHint 格式化面向开发者的中文排障提示。
func FormatHint(failed []Failure, hint Hint) string {
	var b strings.Builder
	b.WriteString("\n[开发依赖未就绪] 本地开发服务无法连接：\n")
	for _, f := range failed {
		fmt.Fprintf(&b, "  - %s (%s): %s\n", f.Name, f.Target, f.Err)
	}
	if hint.SetupCmd != "" {
		fmt.Fprintf(&b, "\n请先在仓库根目录启动本地开发库容器（首次初始化请运行 %s）：\n", hint.SetupCmd)
	} else {
		b.WriteString("\n请先在仓库根目录启动本地开发库容器：\n")
	}
	fmt.Fprintf(&b, "  %s\n\n", hint.StartCmd)
	return b.String()
}

// Require 探测指向本机的本地开发依赖；有不可达项时输出中文排障提示并干净退出（无原始 panic 堆栈）。
// 若所有目标均指向远端地址，跳过本地容器提示，交由后续连接逻辑报错。
func Require(w io.Writer, targets []Target, hint Hint) {
	localTargets := LoopbackOnly(targets)
	if len(localTargets) == 0 {
		return
	}
	failed := Probe(localTargets, DefaultTimeout)
	if len(failed) == 0 {
		return
	}
	fmt.Fprint(w, FormatHint(failed, hint))
	os.Exit(1)
}
