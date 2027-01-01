#!/usr/bin/env bash
set +x
set -euo pipefail

# qadmin 正式流水线 SSH 发布脚本：通过 Jenkins withCredentials + pinned known_hosts(SSH_KNOWN_HOSTS_FILE) 发布，不依赖 Publish Over SSH。
: "${SSH_HOST:?缺少 SSH_HOST}" "${SSH_PORT:?缺少 SSH_PORT}"
: "${SSH_USER:?需要 Jenkins SSH 用户名}" "${SSHPASS:?需要 Jenkins SSH 密码}"
: "${REMOTE_DIR:?缺少 REMOTE_DIR}" "${DEPLOY_COMPONENT:?缺少 DEPLOY_COMPONENT}"
REMOTE_TIMEOUT_SECONDS=${REMOTE_TIMEOUT_SECONDS:-600}
export SSHPASS

cd "$(dirname -- "${BASH_SOURCE[0]}")/../.."
known_hosts="${SSH_KNOWN_HOSTS_FILE:-$PWD/server_data/demo_deploy/jenkins_known_hosts}"
prepared="$PWD/ci_artifacts/prepared"

for tool in ssh scp timeout; do
    command -v "$tool" >/dev/null || { echo "ERROR: Jenkins agent 缺少 $tool" >&2; exit 127; }
done
if ! command -v sshpass >/dev/null 2>&1; then
    if [ "$(id -u)" -eq 0 ] && command -v apt-get >/dev/null 2>&1; then
        echo '[SSH] Jenkins agent 安装 sshpass...'
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get install -y -qq sshpass
    else
        echo 'ERROR: Jenkins agent 缺少 sshpass' >&2
        exit 127
    fi
fi

test -s "$known_hosts" || { echo "ERROR: 缺少固定主机指纹文件: $known_hosts" >&2; exit 1; }
if ! grep -Eq '^[[:space:]]*[^#[:space:]]' "$known_hosts"; then
    echo "ERROR: 固定主机指纹文件不含任何有效主机密钥（仅含注释或空行）: $known_hosts；请在 Jenkins 凭据 SSH_KNOWN_HOSTS_FILE 中配置 ssh-keyscan 生成的真实指纹" >&2
    exit 1
fi
[[ $REMOTE_DIR == /* && $REMOTE_DIR != / && $REMOTE_DIR != *'..'* ]] || { echo "ERROR: 非法 REMOTE_DIR: $REMOTE_DIR" >&2; exit 2; }

case "$DEPLOY_COMPONENT" in
    server_go)
        payload="qadmin_go.tar.zst"
        : "${DEPLOY_TAG:?缺少 DEPLOY_TAG}"
        remote_deploy=(bash deploy.sh qadmin_go "$DEPLOY_TAG" production image)
        ;;
    server)
        payload="qadmin_nest.tar.zst"
        : "${DEPLOY_TAG:?缺少 DEPLOY_TAG}"
        remote_deploy=(bash deploy.sh qadmin_nest "$DEPLOY_TAG" production image)
        ;;
    server_rust)
        payload="qadmin_rust.tar.zst"
        : "${DEPLOY_TAG:?缺少 DEPLOY_TAG}"
        remote_deploy=(bash deploy.sh qadmin_rust "$DEPLOY_TAG" production image)
        ;;
    server_admin_ui)
        payload="dist.tar.gz"
        remote_deploy=(bash deploy.sh)
        ;;
    *)
        echo "ERROR: 不支持的 DEPLOY_COMPONENT: $DEPLOY_COMPONENT" >&2
        exit 2
        ;;
esac

files=("$prepared/$payload" "$prepared/deploy.sh" "$prepared/SHA256SUMS")
for file in "${files[@]}"; do
    test -s "$file" || { echo "ERROR: 待上传已验证文件缺失或为空: $file" >&2; exit 1; }
done

ctrl_sock="/tmp/qadmin_ci_ssh_${SSH_HOST//[^A-Za-z0-9]/_}_${SSH_PORT}_$$"
cleanup_ssh() {
    ssh -S "$ctrl_sock" -O exit "$SSH_USER@$SSH_HOST" >/dev/null 2>&1 || true
    rm -f -- "$ctrl_sock"
}
trap cleanup_ssh EXIT

ssh_options=(
    -F /dev/null
    -o StrictHostKeyChecking=yes
    -o "UserKnownHostsFile=$known_hosts"
    -o GlobalKnownHostsFile=/dev/null
    -o ConnectTimeout=15
    -o ServerAliveInterval=15
    -o ServerAliveCountMax=3
    -o PreferredAuthentications=password,keyboard-interactive
    -o PubkeyAuthentication=no
    -o NumberOfPasswordPrompts=1
    -o ControlMaster=auto
    -o "ControlPath=$ctrl_sock"
    -o ControlPersist=60
)
ssh_command=(sshpass -e ssh "${ssh_options[@]}" -p "$SSH_PORT")
remote="$SSH_USER@$SSH_HOST"

printf '[SSH] %s | %s:%s → %s\n' "$DEPLOY_COMPONENT" "$SSH_HOST" "$SSH_PORT" "$REMOTE_DIR"
printf -v mkdir_cmd 'mkdir -p -- %q' "$REMOTE_DIR"
"${ssh_command[@]}" "$remote" "$mkdir_cmd" </dev/null

if command -v rsync >/dev/null 2>&1 && "${ssh_command[@]}" "$remote" 'command -v rsync >/dev/null 2>&1' </dev/null; then
    printf -v rsync_rsh '%q ' ssh "${ssh_options[@]}" -p "$SSH_PORT"
    sshpass -e rsync -az --partial -e "$rsync_rsh" "${files[@]}" "$remote:$REMOTE_DIR/"
else
    sshpass -e scp "${ssh_options[@]}" -P "$SSH_PORT" "${files[@]}" "$remote:$REMOTE_DIR/"
fi

printf -v cd_cmd 'cd -- %q' "$REMOTE_DIR"
printf -v exec_cmd '%q ' "${remote_deploy[@]}"
timeout --foreground --kill-after=10s "${REMOTE_TIMEOUT_SECONDS}s" \
    "${ssh_command[@]}" "$remote" "set -e; $cd_cmd; sha256sum -c SHA256SUMS; $exec_cmd" </dev/null
printf '[SSH] %s 发布完成\n' "$DEPLOY_COMPONENT"
