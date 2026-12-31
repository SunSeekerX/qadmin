#!/usr/bin/env bash
set -euo pipefail

component=${1:?component}
case "$component" in server_go|server|server_rust|server_admin_ui) ;; *) exit 2 ;; esac
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
cd "$root"
[[ ${BUILD_NUMBER:-} =~ ^[1-9][0-9]*$ && ${GIT_COMMIT:-} =~ ^[a-f0-9]{40}$ && -n ${JOB_NAME:-} ]] || { echo '缺少 Jenkins 构建身份'; exit 2; }
[[ $(git rev-parse HEAD) == "$GIT_COMMIT" ]] || { echo '当前源码与 Jenkins 提交不一致'; exit 1; }
out=${CI_ARTIFACT_DIR:-"$root/ci_artifacts"}
work="$root/.agent_tmp/ci_${component}_${BUILD_NUMBER}"
[[ ! -e $work ]] || { echo '本批 CI 暂存已存在，请使用新的构建编号'; exit 1; }
mkdir -p "$work/logs" "$work/payload"
run_step() {
    local name=$1 status started=$SECONDS
    shift
    echo "[$component][$name] 开始 | CI #$BUILD_NUMBER | 日志 $work/logs/$name.log"
    if "$@" > "$work/logs/$name.log" 2>&1; then
        echo "[$component][$name] 完成 | $((SECONDS-started)) 秒"
    else
        status=$?
        tail -n 60 "$work/logs/$name.log"
        echo "[$component][$name] 失败 | 退出码 $status"
        return "$status"
    fi
}
build_frontend() {
    (cd server_admin_ui && pnpm install --frozen-lockfile && node --test scripts/private_sourcemaps.test.mjs && pnpm run build:prod)
}
run_step artifact_contract node --test server_data/dev_tools/ci_artifact.test.mjs
if [[ $component == server_admin_ui ]]; then
    run_step frontend build_frontend
    for file in index.html admin.html build-info.txt; do [[ -s server_admin_ui/dist/$file ]] || { echo "缺少前端产物 $file"; exit 1; }; done
    if command -v pigz >/dev/null 2>&1; then
        run_step frontend_archive tar --use-compress-program='pigz -1' -cf "$work/payload/dist.tar.gz" -C server_admin_ui/dist .
    else
        run_step frontend_archive env GZIP=-1 tar -czf "$work/payload/dist.tar.gz" -C server_admin_ui/dist .
    fi
    cp server_data/dev_tools/deploy_admin_ci.sh "$work/payload/deploy.sh"
else
    command -v docker >/dev/null
    command -v zstd >/dev/null
    case "$component" in server_go) image=qadmin_go ;; server_rust) image=qadmin_rust ;; server) image=qadmin_nest ;; esac
    if [[ $component == server ]]; then
        # 只清本批明确的镜像前端输出，运行时上传目录不在此处。
        rm -rf -- server/web
        mkdir -p server/web
        run_step frontend build_frontend
        cp -a server_admin_ui/dist/. server/web/
    fi
    tag="ci_${BUILD_NUMBER}_${GIT_COMMIT:0:12}"
    if [[ $component == server_go || $component == server_rust ]]; then
        # 这两端的原有契约测试会读取仓库共享 DDL/fixtures。
        # Dockerfile 专属白名单只放构建源码与这些离线资料。
        run_step image env DOCKER_BUILDKIT=1 docker build --platform linux/amd64 -f "$component/Dockerfile_ci" -t "$image:$tag" .
    else
        run_step image env DOCKER_BUILDKIT=1 docker build --platform linux/amd64 -f "$component/Dockerfile_ci" -t "$image:$tag" "$component"
    fi
    run_step image_save bash -o pipefail -c 'docker save "$1" | zstd -3 -T0 > "$2"' _ "$image:$tag" "$work/payload/$image.tar.zst"
    docker image rm -f "$image:$tag" >/dev/null 2>&1 || true
    cp "$component/deploy.sh" "$work/payload/deploy.sh"
fi
node server_data/dev_tools/ci_artifact.mjs pack "$component" "$out" "$work/payload"
# 仅保留最近 5 批组件 CI 暂存目录，防止 workspace .agent_tmp 无限膨胀。
kept=0
while IFS= read -r dir; do
    [[ -d "$dir" ]] || continue
    if [[ "$dir" = "$work" ]]; then kept=$((kept + 1)); continue; fi
    if (( kept < 5 )); then kept=$((kept + 1)); continue; fi
    rm -rf -- "$dir"
done < <(ls -1dt "$root/.agent_tmp/ci_${component}_"* 2>/dev/null || true)
echo "[$component] CI 完成：ci_artifacts；尚未部署"
