//go:build windows

package app

import (
	"strconv"
	"unsafe"

	"golang.org/x/sys/windows"
)

// Windows 下通过远程进程的 PEB 读取 CurrentDirectory。
// 这补上了「升级前残留的 go run 进程没有 PID 登记、exe 在临时目录、cmdline 还是相对路径」的最后缺口：
// 这类进程的真正身份信号只剩工作目录，而 Win32_Process/CIM 都不给它，只能走进程内存。
func processCwdWindows(pid string) string {
	pidUint, err := strconv.ParseUint(pid, 10, 32)
	if err != nil {
		return ""
	}
	handle, err := windows.OpenProcess(windows.PROCESS_QUERY_LIMITED_INFORMATION|windows.PROCESS_VM_READ, false, uint32(pidUint))
	if err != nil {
		return ""
	}
	defer windows.CloseHandle(handle)

	var pbi windows.PROCESS_BASIC_INFORMATION
	infoSize := uint32(unsafe.Sizeof(pbi))
	if err := windows.NtQueryInformationProcess(handle, windows.ProcessBasicInformation, unsafe.Pointer(&pbi), infoSize, &infoSize); err != nil {
		return ""
	}
	if pbi.PebBaseAddress == nil {
		return ""
	}

	var peb windows.PEB
	if err := windows.ReadProcessMemory(handle, uintptr(unsafe.Pointer(pbi.PebBaseAddress)), (*byte)(unsafe.Pointer(&peb)), unsafe.Sizeof(peb), nil); err != nil {
		return ""
	}
	if peb.ProcessParameters == nil {
		return ""
	}

	var params windows.RTL_USER_PROCESS_PARAMETERS
	if err := windows.ReadProcessMemory(handle, uintptr(unsafe.Pointer(peb.ProcessParameters)), (*byte)(unsafe.Pointer(&params)), unsafe.Sizeof(params), nil); err != nil {
		return ""
	}

	path := params.CurrentDirectory.DosPath
	if path.Length == 0 || path.Buffer == nil {
		return ""
	}
	buf := make([]uint16, int(path.Length/2))
	if len(buf) == 0 {
		return ""
	}
	if err := windows.ReadProcessMemory(handle, uintptr(unsafe.Pointer(path.Buffer)), (*byte)(unsafe.Pointer(&buf[0])), uintptr(path.Length), nil); err != nil {
		return ""
	}
	return windows.UTF16ToString(buf)
}
