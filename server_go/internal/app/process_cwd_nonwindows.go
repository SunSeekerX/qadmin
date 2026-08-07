//go:build !windows

package app

func processCwdWindows(pid string) string { return "" }
