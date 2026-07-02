// docker 入口统一包装：先探测 docker 是否可用，可用才执行后面拼来的命令；
// 不可用(没装/没启动)时只打印一行中文提示并 exit 0——既不抛 docker compose 的晦涩 pipe 报错，
// 也不留 bun/npm 的 "script exited with code 1" 退出错误（这就是“只提示、不报错”）。
// 用法: node run_docker.js "docker compose ... [&& npm run xxx]"
const { spawnSync } = require("node:child_process");

const tty = process.stderr.isTTY;
const yellow = (s) => (tty ? `\x1b[33m${s}\x1b[0m` : s);

// docker version 一次同时探测 客户端在不在(ENOENT) 与 守护进程起没起(Server 段拿不到则非 0)
const probe = spawnSync("docker", ["version", "--format", "{{.Server.Version}}"], {
  stdio: ["ignore", "ignore", "ignore"],
});

// ENOENT = 连 docker 命令都找不到（没装或不在 PATH）
if (probe.error && probe.error.code === "ENOENT") {
  console.error(yellow("\n[Docker] 没检测到 docker 命令，请先安装 Docker Desktop 并确认它在 PATH 里：\n  https://www.docker.com/products/docker-desktop/\n"));
  process.exit(0);
}

// 非 0 = docker 装了但守护进程没起（Docker Desktop 没开或还没就绪）
if (probe.status !== 0) {
  console.error(yellow("\n[Docker] Docker 没启动，请先打开 Docker Desktop，等它就绪后再重试。\n"));
  process.exit(0);
}

// docker 就绪：把后面的命令交给系统 shell 执行(Windows=cmd, *nix=/bin/sh，都认 && 和 npm)，原样透传退出码
const command = process.argv.slice(2).join(" ");
const run = spawnSync(command, { shell: true, stdio: "inherit" });
process.exit(run.status === null ? 1 : run.status);
