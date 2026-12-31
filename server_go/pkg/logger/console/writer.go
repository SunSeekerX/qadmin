// Package console handles console line endings before and after logger initialization.
package console

import (
	"bytes"
	"io"
	"os"
	"runtime"
)

func Writer(dst *os.File, env string) io.Writer {
	if env != "development" {
		return dst
	}
	return WindowsWriter(dst)
}

// WindowsWriter also covers pipes used by Air to forward the child's output.
func WindowsWriter(dst *os.File) io.Writer {
	if runtime.GOOS != "windows" {
		return dst
	}
	return crlfWriter{dst}
}

type crlfWriter struct{ dst *os.File }

func (w crlfWriter) Sync() error { return w.dst.Sync() }

func (w crlfWriter) Write(p []byte) (int, error) {
	// Write the whole record at once, without modifying the encoder's buffer.
	extra := bytes.Count(p, []byte("\n")) - bytes.Count(p, []byte("\r\n"))
	if extra == 0 {
		return w.dst.Write(p)
	}
	out := make([]byte, 0, len(p)+extra)
	start := 0
	for i, b := range p {
		if b == '\n' && (i == 0 || p[i-1] != '\r') {
			out = append(out, p[start:i]...)
			out = append(out, '\r')
			start = i
		}
	}
	out = append(out, p[start:]...)
	n, err := w.dst.Write(out)
	if n == len(out) {
		return len(p), err
	}
	// A short write reports bytes consumed from p, excluding inserted CRs.
	for i, b := range p {
		if b == '\n' && (i == 0 || p[i-1] != '\r') {
			n--
		}
		if i >= n {
			return i, err
		}
	}
	return len(p), err
}
