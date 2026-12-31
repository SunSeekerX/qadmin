// docker 入口统一包装:未就绪时启动 Docker Desktop,等待守护进程就绪后执行命令;
// 没装、启动失败或等待超时时打印中文提示并以非零退出码结束.
// 用法: node run_docker.js "docker compose ... [&& npm run xxx]"
const { spawnSync } = require("node:child_process");
const { setTimeout: delay } = require("node:timers/promises");

const tty = process.stderr.isTTY;
const yellow = (s) => (tty ? `\x1b[33m${s}\x1b[0m` : s);

// 同时探测客户端是否存在和守护进程是否就绪,限制单次探测耗时.
const probeDocker = (timeout = 5000) => spawnSync("docker", ["version", "--format", "{{.Server.Version}}"], {
  stdio: "ignore",
  timeout,
});

const main = async () => {
  let probe = probeDocker();

  if (probe.error && probe.error.code === "ENOENT") {
    console.error(yellow("\n[Docker] 没检测到 docker 命令,请先安装 Docker Desktop 并确认它在 PATH 里:\n  https://www.docker.com/products/docker-desktop/\n"));
    process.exitCode = 1;
    return;
  }

  if (probe.status !== 0) {
    console.error(yellow("\n[Docker] Docker 未就绪,正在启动 Docker Desktop..."));
    const start = spawnSync("docker", ["desktop", "start", "--detach"], {
      stdio: ["ignore", "pipe", "pipe"],
      encoding: "utf8",
      timeout: 15000,
    });
    if (start.status !== 0) {
      console.error(yellow("\n[Docker] 自动启动 Docker Desktop 失败,请手动打开后重试."), start.error ?? start.stderr);
      process.exitCode = 1;
      return;
    }

    console.error(yellow("[Docker] 等待 Docker 就绪,最多 120 秒..."));
    const deadline = Date.now() + 120000;
    while (Date.now() < deadline) {
      probe = probeDocker(Math.max(1, Math.min(5000, deadline - Date.now())));
      if (probe.status === 0) break;
      await delay(Math.min(2000, Math.max(0, deadline - Date.now())));
    }
    if (probe.status !== 0) {
      console.error(yellow("\n[Docker] 等待 Docker 就绪超时,请检查 Docker Desktop 状态后重试.\n"));
      process.exitCode = 1;
      return;
    }
    console.error("[Docker] Docker 已就绪,继续执行命令.\n");
  }

  // docker 就绪:交给系统 shell 执行,原样透传退出码.
  const command = process.argv.slice(2).join(" ");
  const run = spawnSync(command, { shell: true, stdio: "inherit" });
  process.exit(run.status === null ? 1 : run.status);
};

main().catch((error) => {
  console.error("[Docker] 执行失败:", error);
  process.exitCode = 1;
});
