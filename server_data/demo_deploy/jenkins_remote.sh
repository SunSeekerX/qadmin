#!/usr/bin/env bash
set +x
set -euo pipefail

# SSH 密码仅由 Jenkins withCredentials 临时绑定,通过 sshpass 环境变量读取。
: "${SSH_HOST:?缺少 SSH_HOST}" "${SSH_PORT:?缺少 SSH_PORT}"
: "${SSH_USER:?需要 Jenkins 用户名绑定}" "${SSHPASS:?需要 Jenkins 密码绑定}"
: "${REMOTE_TIMEOUT_SECONDS:?缺少远端命令时限}"
export SSHPASS

cd "$(dirname "$0")/../.."
known_hosts="${SSH_KNOWN_HOSTS_FILE:-$PWD/server_data/demo_deploy/jenkins_known_hosts}"
for tool in ssh scp timeout; do
    command -v "$tool" >/dev/null || { echo "ERROR: Jenkins agent 缺少 $tool"; exit 127; }
done
if ! command -v sshpass >/dev/null; then
    if [ "$(id -u)" -eq 0 ] && command -v apt-get >/dev/null; then
        echo '[SSH] Jenkins agent 安装 sshpass...'
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get install -y -qq sshpass
    else
        echo 'ERROR: Jenkins agent 缺少 sshpass,请在 agent 安装 sshpass 后重试'
        exit 127
    fi
fi

# 公钥来自本机已有 known_hosts,已核对目标机。禁止自动接受新主机指纹。
ssh_options=(-F /dev/null -o StrictHostKeyChecking=yes -o "UserKnownHostsFile=$known_hosts"
    -o GlobalKnownHostsFile=/dev/null -o ConnectTimeout=15 -o ServerAliveInterval=15
    -o ServerAliveCountMax=3 -o PreferredAuthentications=password,keyboard-interactive
    -o PubkeyAuthentication=no -o NumberOfPasswordPrompts=1)
ssh_command=(sshpass -e ssh "${ssh_options[@]}" -p "$SSH_PORT")
remote="$SSH_USER@$SSH_HOST"

case "${1:?需要 reset 或 deploy 操作}" in
    reset)
        remote_dir="${RESET_DIR:?缺少 RESET_DIR}"
        files=(server_data/demo_deploy/reset_data.sh server_data/shared/mysql/init.sql
            server_data/shared/clickhouse/clickhouse_ddl.sql)
        remote_args=(bash reset_data.sh)
        ;;
    deploy)
        remote_dir="${REMOTE_DIR:?缺少 REMOTE_DIR}"
        files=("${ARTIFACT:?缺少部署包}" "${DEPLOY_SOURCE_DIR:?缺少源码目录}/${DEPLOY_SCRIPT:?缺少部署脚本}")
        remote_args=(bash "$DEPLOY_SCRIPT" "${DEPLOY_IMAGE:?缺少镜像名}"
            "${BUILD_NUMBER:?缺少构建编号}" "${DEPLOY_ENV:?缺少部署环境}" "${DEPLOY_MODE:?缺少部署模式}")
        ;;
    *) echo 'ERROR: 仅支持 reset 或 deploy 操作'; exit 2 ;;
esac

for file in "${files[@]}"; do
    test -s "$file" || { echo "ERROR: 待传输文件不存在或为空: $file"; exit 1; }
done
printf '[SSH] %s | %s:%s | %s\n' "$1" "$SSH_HOST" "$SSH_PORT" "$remote_dir"
printf -v prepare_command 'mkdir -p -- %q' "$remote_dir"
"${ssh_command[@]}" "$remote" "$prepare_command" </dev/null
# 显式文件清单平铺传输,不传 .env、配置目录及 Jenkins 凭据。
sshpass -e scp "${ssh_options[@]}" -P "$SSH_PORT" "${files[@]}" "$remote:$remote_dir/"
printf -v cd_command 'cd -- %q' "$remote_dir"
printf -v exec_command '%q ' "${remote_args[@]}"
# 目标机跨任务共享排他锁（发布与清库严格互斥）：
#   - reset: 非阻塞抢锁，若当前正在发布或清库则立刻拒绝，不排队执行第二次破坏性重置
#   - deploy: 阻塞等待最多 20 分钟，等进行中的清库恢复容器后再安全切容器
op_lock="/var/lock/qadmin_demo_op.lock"
if [ "$1" = "reset" ]; then
    remote_body="set -euo pipefail; if command -v flock >/dev/null 2>&1; then exec 8>${op_lock}; if ! flock -n 8; then echo 'ERROR: 目标机正在执行演示站发布或清库（锁: ${op_lock}），拒绝并发清库' >&2; exit 1; fi; fi; ${cd_command}; ${exec_command}"
else
    remote_body="set -euo pipefail; if command -v flock >/dev/null 2>&1; then exec 8>${op_lock}; if ! flock -w 1200 8; then echo 'ERROR: 等待演示站操作锁超时（20min，锁: ${op_lock}）' >&2; exit 1; fi; fi; ${cd_command}; ${exec_command}"
fi
# SSH 非零退出和本地等待超时直接传给 Jenkins sh;reset 不重试。
timeout --foreground --kill-after=10s "${REMOTE_TIMEOUT_SECONDS}s" \
    "${ssh_command[@]}" "$remote" "$remote_body" </dev/null
