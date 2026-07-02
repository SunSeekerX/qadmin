package app

import (
	"fmt"
	"os/exec"
	"runtime"
	"strings"
	"time"
)

func killPort(port int) {
	if runtime.GOOS == "windows" {
		killPortWindows(port)
	} else {
		killPortUnix(port)
	}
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
