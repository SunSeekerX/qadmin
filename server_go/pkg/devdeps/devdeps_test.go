package devdeps

import (
	"net"
	"strings"
	"testing"
	"time"
)

func TestProbeAndFormatHint(t *testing.T) {
	mysqlLn, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen mysql stub: %v", err)
	}
	defer mysqlLn.Close()

	redisLn, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen redis stub: %v", err)
	}
	defer redisLn.Close()

	targets := []Target{
		AddrTarget("MySQL", mysqlLn.Addr().String()),
		AddrTarget("Redis", redisLn.Addr().String()),
	}
	if failed := Probe(targets, time.Second); len(failed) != 0 {
		t.Fatalf("expected all deps ready, got: %+v", failed)
	}

	_ = mysqlLn.Close()
	failed := Probe(targets, time.Second)
	if len(failed) != 1 || failed[0].Name != "MySQL" {
		t.Fatalf("expected single MySQL failure, got: %+v", failed)
	}

	hint := FormatHint(failed, Hint{StartCmd: "pnpm run up", SetupCmd: "pnpm run setup"})
	for _, want := range []string{"[开发依赖未就绪]", "MySQL", "pnpm run up", "pnpm run setup"} {
		if !strings.Contains(hint, want) {
			t.Fatalf("expected hint to contain %q, got:\n%s", want, hint)
		}
	}
}
