package app

import (
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
	"time"
)

// [人工决策-2026-08-06 22:48:00] killPort 只杀「本项目自己的」残留进程，撞端口的外部进程一律不杀、只报错。
// 判例：qadmin 与同源项目 llysc 的 server_go 曾都配 dev 9711 + /api-go（qadmin 已让开到 9721），
// 当时 killPort 按端口拿到 PID 就 taskkill /F，等于 qadmin 一启动就把 llysc 的服务强杀——
// 多窗口并行开发时表现为「另一个项目的后端莫名掉线」，极难归因。
//
// 归属判定用 PID 文件（tmp/dev_server.pid），不用可执行文件路径前缀：
// 后者对 air 有效（产物在 <root>/tmp/），但 `go run ./cmd/server` 与 IDE 调试的二进制在系统临时目录，
// 路径判定会把「本项目上一次的开发进程」误判成外部进程而 panic，把开发链路堵死——
// 而 go run 恰是 README 列在第一条的常用启动方式，这个误判会稳定复现。
// PID 文件由本进程启动时写入（见 writeDevPidFile），只要占用端口的 PID 在文件里登记过，
// 就一定是本项目某次启动留下的，与二进制落在哪无关。
// 兜底仍保留路径判定：PID 文件缺失（首次启动/被清理）时，落在项目根内的进程仍认作自己人。
func killPort(port int) {
	if runtime.GOOS == "windows" {
		killPortWindows(port)
	} else {
		killPortUnix(port)
	}
}

// dev PID 文件路径：记录本项目历次开发启动的 PID，供 killPort 判定端口占用者是否是自己人
func devPidFilePath() string {
	root := projectRoot()
	if root == "" {
		return ""
	}
	return filepath.Join(root, "tmp", "dev_server.pid")
}

// 登记项：PID + 该进程启动时刻 + 本次开机标识。三者齐备才认「自己人」。
// 为什么裸 PID 不够：操作系统会复用 PID（重启机器、长期开发、反复失败启动都会放大概率），
// 只按数字相等认自己人，等于给「无关进程恰好占了目标端口且 PID 撞上」开了强杀的洞。
// 为什么还要 bootID：processStartTime 在 Linux 下取的是「自开机以来的时钟节拍数」，
// 重启后计数从零重开，同一个 PID+startTime 组合完全可能在下次开机时重现（实测同一节拍内
// 启动的两个进程 startTime 相同，节拍粒度通常 10ms）——只比这两项则重启后仍可能误判。
// 加上开机标识后，跨重启的登记项一律不再匹配；而同一次开机内 PID 唯一、startTime 单调，
// 被复用的 PID 其 startTime 必然更大，不会与旧登记项相等。
type devPidEntry struct {
	pid       string
	startTime string
	bootID    string
}

// 启动时登记本进程（追加，保留近若干条以覆盖「上一次残留」场景）。
// tmp/ 已在 .gitignore 与 air 的 exclude_dir 中，写此文件不会进仓库、也不会触发热重载循环。
func writeDevPidFile() {
	path := devPidFilePath()
	if path == "" {
		return
	}
	if err := os.MkdirAll(filepath.Dir(path), 0o777); err != nil {
		appLog.Warnf("[PortCleanup] 创建 PID 文件目录失败(不影响启动): %v", err)
		return
	}
	selfPid := fmt.Sprintf("%d", os.Getpid())
	// 取不到本进程启动时刻/开机标识时不登记：宁可这次残留靠路径判定兜底（air 场景仍有效），
	// 也不写一条无法校验复用的记录进去——那正是本次要堵的洞
	selfStart := processStartTime(selfPid)
	selfBoot := bootID()
	if selfStart == "" || selfBoot == "" {
		appLog.Warnf("[PortCleanup] 取本进程启动时刻/开机标识失败，跳过 PID 登记(不影响启动)")
		return
	}
	entries := append(readDevPids(), devPidEntry{pid: selfPid, startTime: selfStart, bootID: selfBoot})
	// 只留最近 20 条，避免文件无界增长
	if len(entries) > 20 {
		entries = entries[len(entries)-20:]
	}
	var lines []string
	for _, e := range entries {
		lines = append(lines, strings.Join([]string{e.pid, e.startTime, e.bootID}, "\t"))
	}
	if err := os.WriteFile(path, []byte(strings.Join(lines, "\n")), 0o666); err != nil {
		appLog.Warnf("[PortCleanup] 写 PID 文件失败(不影响启动): %v", err)
	}
}

// 读已登记的 PID 列表；文件不存在返回空列表。
// 字段不全的行（本次改动前写下的裸 PID、或缺 bootID 的中间格式）直接丢弃：
// 它们无法校验 PID 复用，认了即是留洞。丢弃的代价只是这次不自动清理、退到路径判定，可接受
func readDevPids() []devPidEntry {
	path := devPidFilePath()
	if path == "" {
		return nil
	}
	data, err := os.ReadFile(path)
	if err != nil {
		return nil
	}
	var entries []devPidEntry
	for _, line := range strings.Split(string(data), "\n") {
		fields := strings.Split(strings.TrimSpace(line), "\t")
		if len(fields) != 3 {
			continue
		}
		pid, startTime, boot := strings.TrimSpace(fields[0]), strings.TrimSpace(fields[1]), strings.TrimSpace(fields[2])
		if pid == "" || startTime == "" || boot == "" {
			continue
		}
		entries = append(entries, devPidEntry{pid: pid, startTime: startTime, bootID: boot})
	}
	return entries
}

// 本次开机的唯一标识：只有 startTime 是「相对开机」的平台才需要它（详见 devPidEntry 注释）。
// Linux 的 /proc/<pid>/stat starttime 是自开机以来的时钟节拍数，重启后从零重开，故必须读
// /proc/sys/kernel/random/boot_id（每次开机重新生成）把跨重启的登记项区分开。
// Windows(CreationDate) 与 darwin/bsd(ps lstart) 取到的是绝对时刻，本身跨重启不会重复，
// 返回固定串即可——不是偷懒，是这些平台上该维度已由 startTime 自身覆盖。
func bootID() string {
	if runtime.GOOS != "linux" {
		return "abs" // startTime 已是绝对时刻，无需额外开机标识
	}
	data, err := os.ReadFile("/proc/sys/kernel/random/boot_id")
	if err != nil {
		return ""
	}
	return strings.TrimSpace(string(data))
}

// 该 PID 是否由本项目某次开发启动登记过：要求 PID 与启动时刻同时匹配，
// 以此排除「PID 被系统复用后落到无关进程」的情形（详见 devPidEntry 注释）
func isRegisteredDevPid(pid string) bool {
	entries := readDevPids()
	if len(entries) == 0 {
		return false
	}
	matchedPid := false
	for _, e := range entries {
		if e.pid == pid {
			matchedPid = true
			break
		}
	}
	if !matchedPid {
		return false
	}
	// 只有 PID 命中时才去查启动时刻/开机标识（避免对每个候选进程都多开一次子进程）
	current := processStartTime(pid)
	currentBoot := bootID()
	if current == "" || currentBoot == "" {
		return false // 查不到判据无法证明是自己人，保守不认
	}
	for _, e := range entries {
		if e.pid == pid && e.startTime == current && e.bootID == currentBoot {
			return true
		}
	}
	return false
}

// 取指定进程的启动时刻字符串；失败返回空串。
// 本进程与候选进程都走本函数，故只要求「同实现下可比」，不要求跨平台格式统一。
func processStartTime(pid string) string {
	if runtime.GOOS == "linux" {
		// /proc/<pid>/stat 第 22 个字段 starttime（自系统启动以来的时钟节拍数），
		// 同一次开机内对某进程恒定且不随 PID 复用继承，正是需要的判据。
		// comm 字段（第 2 个）可能含空格与括号，故从最后一个 ')' 之后开始切分。
		data, err := os.ReadFile(fmt.Sprintf("/proc/%s/stat", pid))
		if err != nil {
			return ""
		}
		idx := strings.LastIndex(string(data), ")")
		if idx < 0 {
			return ""
		}
		fields := strings.Fields(string(data)[idx+1:])
		// 切掉 pid 与 comm 后，state 是 fields[0]，故 starttime(第22字段) 在 fields[19]
		if len(fields) < 20 {
			return ""
		}
		return fields[19]
	}
	if runtime.GOOS == "windows" {
		out, err := exec.Command("wmic", "process", "where", fmt.Sprintf("ProcessId=%s", pid), "get", "CreationDate", "/value").Output()
		if err == nil {
			for _, line := range strings.Split(string(out), "\n") {
				if after, ok := strings.CutPrefix(strings.TrimSpace(line), "CreationDate="); ok {
					if v := strings.TrimSpace(after); v != "" {
						return v
					}
				}
			}
		}
		// Windows 11 24H2 起 wmic 已移除，退到 PowerShell CIM
		psOut, psErr := exec.Command("powershell", "-NoProfile", "-Command",
			fmt.Sprintf("(Get-CimInstance Win32_Process -Filter \"ProcessId=%s\").CreationDate.ToString('o')", pid)).Output()
		if psErr != nil {
			return ""
		}
		return strings.TrimSpace(string(psOut))
	}
	// 其余平台（darwin/bsd）：ps 取进程启动时刻
	out, err := exec.Command("ps", "-o", "lstart=", "-p", pid).Output()
	if err != nil {
		return ""
	}
	return strings.TrimSpace(string(out))
}

// 本项目根目录（server_go/），用于判定端口占用者是否属于本项目
func projectRoot() string {
	cwd, err := os.Getwd()
	if err != nil {
		return ""
	}
	root, err := filepath.Abs(cwd)
	if err != nil {
		return ""
	}
	return root
}

// 判定该进程是否属于本项目，四个判据依次尝试，任一成立即认：
//
//	① PID 文件登记（PID+启动时刻+开机标识三因子）——覆盖 go run / IDE 调试，其二进制在系统临时目录
//	② 工作目录落在本项目根内——覆盖「升级到本版之前就已残留的 go run 进程」：那种进程没有新格式登记项，
//	   ①必然失配，若只剩④就会被判成外部进程，逼用户先手工清一次才能恢复自动清理。
//	   本判据可靠是因为本程序必须以 server_go/ 为 cwd 才能读到 ./config/config.<env>.yaml，
//	   所以「cwd 在项目根内」对本项目的开发进程恒成立，而邻居项目的进程 cwd 必在其自己的目录下。
//	   Windows 不走 Win32_Process/CIM（它们确实没有 cwd），而是改读远程进程 PEB 的 CurrentDirectory；
//	   因而升级前残留的 go run 进程在 Windows 上也能被②认出，不再需要人工清一次。
//	③ 自身命令行里出现本项目根路径——覆盖 air 场景（Windows 上其命令行即 <root>\tmp\server.exe 绝对路径），
//	   以及从项目目录里用绝对路径启动的姿势。只查进程自己，刻意不向上追溯父进程链，理由见下。
//	④ 可执行文件路径前缀——覆盖 air 的 tmp/ 产物、以及 PID 文件被清理后的情形
//
// 四者都不成立才算外部进程。
//
// 已知边界（`go run` 判据③为什么无效）：
// 实测 Linux 下 go run 的父子两层信息为
//
//	子(listen 者) cmdline = /tmp/go-build.../exe/server   ← 不含项目路径
//	父            cmdline = go run ./cmd/server           ← 项目路径是相对的 ./cmd/server
//
// 即便向上追溯父链也拿不到项目根的绝对路径，③ 对该场景无效；该场景真正可靠的信号一直是②(cwd)。
// 曾尝试用「追溯 4 层父进程链」来补，实测证明那是错的：祖先里常有一个 shell，其命令行可能含项目路径
// （如 sh -c "cd <root> && ..."、脚本/CI 调用），于是「碰巧由同一个 shell 启动的邻居项目进程」也会被
// 认成自己人而被强杀——为补一个一次性缺口引入常态误杀，得不偿失。故维持只查自身。
func isOwnProcess(pid string, exePath string) bool {
	if isRegisteredDevPid(pid) {
		return true
	}
	if isCwdUnderProjectRoot(pid) {
		return true
	}
	if isCmdlineUnderProjectRoot(pid) {
		return true
	}
	if exePath == "" {
		return false
	}
	root := projectRoot()
	if root == "" {
		return false
	}
	abs, err := filepath.Abs(exePath)
	if err != nil {
		return false
	}
	rel, err := filepath.Rel(root, abs)
	if err != nil {
		return false
	}
	// rel 以 .. 开头说明在项目根之外
	return !strings.HasPrefix(rel, "..")
}

// 该进程的工作目录是否落在本项目根内（判据②，理由见 isOwnProcess 注释）。
// 只有 Linux/darwin 能拿到别的进程的 cwd；取不到一律返回 false，交给后续判据。
func isCwdUnderProjectRoot(pid string) bool {
	cwd := processCwd(pid)
	if cwd == "" {
		return false
	}
	root := projectRoot()
	if root == "" {
		return false
	}
	rel, err := filepath.Rel(root, cwd)
	if err != nil {
		return false
	}
	return !strings.HasPrefix(rel, "..")
}

// 该进程自身的命令行里是否含本项目根路径（判据③，理由与已知边界见 isOwnProcess 注释）。
// 只查自身、不追溯父链：父链里常有 shell，其命令行可能含项目路径，会把邻居项目误认成自己人。
func isCmdlineUnderProjectRoot(pid string) bool {
	root := projectRoot()
	if root == "" {
		return false
	}
	cmdline := processCmdline(pid)
	if cmdline == "" {
		return false
	}
	// 统一大小写与分隔符再比：Windows 路径大小写不敏感，且命令行里可能是 D:\a\b 而 projectRoot() 是 D:/a/b
	normalize := func(s string) string {
		return strings.ToLower(strings.ReplaceAll(s, "\\", "/"))
	}
	return strings.Contains(normalize(cmdline), normalize(root))
}

// 取指定进程的完整命令行；拿不到返回空串
func processCmdline(pid string) string {
	if runtime.GOOS == "windows" {
		out, err := exec.Command("wmic", "process", "where", fmt.Sprintf("ProcessId=%s", pid), "get", "CommandLine", "/value").Output()
		if err == nil {
			for _, line := range strings.Split(string(out), "\n") {
				if after, ok := strings.CutPrefix(strings.TrimSpace(line), "CommandLine="); ok {
					if v := strings.TrimSpace(after); v != "" {
						return v
					}
				}
			}
		}
		// Windows 11 24H2 起 wmic 已移除，退到 PowerShell CIM
		psOut, psErr := exec.Command("powershell", "-NoProfile", "-Command",
			fmt.Sprintf("(Get-CimInstance Win32_Process -Filter \"ProcessId=%s\").CommandLine", pid)).Output()
		if psErr != nil {
			return ""
		}
		return strings.TrimSpace(string(psOut))
	}
	// unix: /proc/<pid>/cmdline 以 NUL 分隔各参数，换成空格便于包含判断
	data, err := os.ReadFile(fmt.Sprintf("/proc/%s/cmdline", pid))
	if err != nil {
		return ""
	}
	return strings.TrimSpace(strings.ReplaceAll(string(data), "\x00", " "))
}

// 取指定进程的工作目录；拿不到返回空串。
// Linux 读 /proc/<pid>/cwd 符号链接；darwin 用 lsof -d cwd；Windows 走远程进程 PEB 的 CurrentDirectory。
func processCwd(pid string) string {
	switch runtime.GOOS {
	case "linux":
		path, err := os.Readlink(fmt.Sprintf("/proc/%s/cwd", pid))
		if err != nil {
			return ""
		}
		return path
	case "darwin":
		out, err := exec.Command("lsof", "-a", "-p", pid, "-d", "cwd", "-Fn").Output()
		if err != nil {
			return ""
		}
		for _, line := range strings.Split(string(out), "\n") {
			if after, ok := strings.CutPrefix(strings.TrimSpace(line), "n/"); ok {
				return "/" + strings.TrimSpace(after)
			}
		}
		return ""
	case "windows":
		return processCwdWindows(pid)
	default:
		return ""
	}
}

// 端口被外部进程占用：不杀，直接 panic 并指明疑似端口配置冲突。
// 提示里仍给出「怎么手动清」的具体命令：四条判据已覆盖常规场景，
// 但仍可能落到这里——例如查询进程信息的命令本身失败（wmic 被移除且 PowerShell 也不可用）、
// 或进程以别的用户身份运行导致 /proc、ReadProcessMemory 与 CIM 都读不到。那些情形下自动判定无从下手，
// 与「端口真被邻居项目占了」在外观上一致，故两种可能都写清楚，让用户一眼能分辨。
func refuseForeignProcess(port int, pid string, exePath string) {
	appLog.Warnf("[PortCleanup] port %d occupied by PID %s", port, pid)
	if exePath != "" {
		appLog.Warnf("[PortCleanup] image: %s", exePath)
	}
	appLog.Warnf("[PortCleanup] NOT recognized as this project's process — refusing to kill (root=%s)", projectRoot())
	killHint := fmt.Sprintf("kill -9 %s", pid)
	if runtime.GOOS == "windows" {
		killHint = fmt.Sprintf("taskkill /PID %s /F", pid)
	}
	panic(fmt.Sprintf(
		"端口 %d 被无法确认归属的进程占用(PID %s, 镜像 %s)。\n"+
			"  · 若那是别的项目的服务：本项目端口配错了，请检查 config.development.yaml（本项目 dev 应为 9721）\n"+
			"  · 若那其实是本项目上一次的开发进程：手动清理一次即可 —— %s\n"+
			"    已知会落到这里的情形：查询进程信息失败、或进程属别的用户。清掉后正常启动一次，PID 登记文件即生效，后续自动清理",
		port, pid, exePath, killHint))
}

func killPortWindows(port int) {
	out, err := exec.Command("cmd", "/C", fmt.Sprintf("netstat -ano | findstr :%d | findstr LISTENING", port)).Output()
	if err != nil || len(out) == 0 {
		appLog.Infof("[PortCleanup] port %d is free", port)
		return
	}

	pids := make(map[string]bool)
	for _, line := range strings.Split(strings.TrimSpace(string(out)), "\n") {
		parts := strings.Fields(strings.TrimSpace(line))
		if len(parts) == 0 {
			continue
		}
		pid := parts[len(parts)-1]
		if pid != "" && pid != "0" {
			pids[pid] = true
		}
	}

	if len(pids) == 0 {
		appLog.Infof("[PortCleanup] port %d is free", port)
		return
	}

	for pid := range pids {
		exePath := windowsProcessPath(pid)
		// 进程已退出（air 热重载期间 PID 变动频繁）：端口即将释放，静默跳过。
		// 不做这层预检时 taskkill 会对空 PID 报「拒绝访问」，日志完全指不到真因。
		if exePath == "" && !windowsProcessExists(pid) {
			appLog.Infof("[PortCleanup] port %d: PID %s already gone, treating as free", port, pid)
			continue
		}
		if !isOwnProcess(pid, exePath) {
			refuseForeignProcess(port, pid, exePath)
		}
		appLog.Infof("[PortCleanup] killing PID %s on port %d", pid, port)
		killOut, killErr := exec.Command("taskkill", "/PID", pid, "/F").CombinedOutput()
		if killErr != nil {
			appLog.Warnf("[PortCleanup] failed to kill PID %s: %s %v", pid, string(killOut), killErr)
		} else {
			appLog.Infof("[PortCleanup] killed PID %s", pid)
		}
	}

	time.Sleep(500 * time.Millisecond)
}

// 取 Windows 进程的可执行文件路径；进程不存在或查询失败返回空串。
// 先试 wmic（快、无需加载 PS 运行时），Windows 11 24H2 起 wmic 已移除，故退到 PowerShell CIM。
func windowsProcessPath(pid string) string {
	out, err := exec.Command("wmic", "process", "where", fmt.Sprintf("ProcessId=%s", pid), "get", "ExecutablePath", "/value").Output()
	if err == nil {
		for _, line := range strings.Split(string(out), "\n") {
			line = strings.TrimSpace(line)
			if after, ok := strings.CutPrefix(line, "ExecutablePath="); ok {
				if path := strings.TrimSpace(after); path != "" {
					return path
				}
			}
		}
	}
	psOut, psErr := exec.Command("powershell", "-NoProfile", "-Command",
		fmt.Sprintf("(Get-CimInstance Win32_Process -Filter \"ProcessId=%s\").ExecutablePath", pid)).Output()
	if psErr != nil {
		return ""
	}
	return strings.TrimSpace(string(psOut))
}

func windowsProcessExists(pid string) bool {
	out, err := exec.Command("tasklist", "/FI", fmt.Sprintf("PID eq %s", pid), "/NH").Output()
	if err != nil {
		return false
	}
	return strings.Contains(string(out), pid)
}

func killPortUnix(port int) {
	out, err := exec.Command("lsof", "-ti", fmt.Sprintf(":%d", port)).Output()
	if err != nil || len(out) == 0 {
		appLog.Infof("[PortCleanup] port %d is free", port)
		return
	}

	for _, pid := range strings.Split(strings.TrimSpace(string(out)), "\n") {
		pid = strings.TrimSpace(pid)
		if pid == "" {
			continue
		}
		exePath := unixProcessPath(pid)
		if exePath == "" && !unixProcessExists(pid) {
			appLog.Infof("[PortCleanup] port %d: PID %s already gone, treating as free", port, pid)
			continue
		}
		if !isOwnProcess(pid, exePath) {
			refuseForeignProcess(port, pid, exePath)
		}
		appLog.Infof("[PortCleanup] killing PID %s on port %d", pid, port)
		killOut, killErr := exec.Command("kill", "-9", pid).CombinedOutput()
		if killErr != nil {
			appLog.Warnf("[PortCleanup] failed to kill PID %s: %s %v", pid, string(killOut), killErr)
		} else {
			appLog.Infof("[PortCleanup] killed PID %s", pid)
		}
	}

	time.Sleep(500 * time.Millisecond)
}

// 取 unix 进程的可执行文件路径：Linux 读 /proc/<pid>/exe，其它平台退到 lsof
func unixProcessPath(pid string) string {
	if runtime.GOOS == "linux" {
		if path, err := os.Readlink(fmt.Sprintf("/proc/%s/exe", pid)); err == nil {
			return path
		}
		return ""
	}
	out, err := exec.Command("lsof", "-p", pid, "-Fn", "-d", "txt").Output()
	if err != nil {
		return ""
	}
	for _, line := range strings.Split(string(out), "\n") {
		if after, ok := strings.CutPrefix(strings.TrimSpace(line), "n"); ok {
			return strings.TrimSpace(after)
		}
	}
	return ""
}

func unixProcessExists(pid string) bool {
	return exec.Command("kill", "-0", pid).Run() == nil
}
