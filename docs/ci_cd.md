# 提交验证与手动发布

日常仍使用现有四个 Jenkins 任务，直接点击“立即构建”，没有新增参数、CI 任务或插件要求。只有本次构建的直接原因包含 Jenkins UserIdCause 才进入发布阶段；push、webhook、SCM 和 upstream 启动均只验证、构建和归档，不访问生产发布凭据。

## 当前提交的制品

工作区 .ci_verified/组件/完整提交号 保存本组件已验证的完整归档、清单和摘要。项目、组件、提交、原任务、大小或 SHA256 不符时，仅移除这个提交的坏缓存并重新构建；检查失败不进入发布，不改用其他版本。构建在唯一临时目录完成并校验，成功后原子封存。

手动发布命中当前提交的有效缓存时，直接发布同一制品；未命中时，在同一次任务中自动完成必要检查和构建，再消费刚生成的制品，不需要用户选择任务或编号。新 Jenkins agent 或清空工作区会丢缓存，此时会重新构建，不把缓存机制说成跨机器制品服务。disableConcurrentBuilds 保留，新的 push 不会中止当前任务。

每次归档 ci_artifacts/ci_manifest.json、release.tar.gz 和 SHA256SUMS；清单包含项目、组件、完整提交、原构建任务/编号、验证通过状态、大小和 SHA256。内部只含镜像归档（前端为静态包）和同一提交的部署脚本，生产配置不进包。日志只归档本批目录，缓存不代替 Jenkins 已有制品存档。

## 启动方式

保持现有任务路径：server_go/Jenkinsfile、server/Jenkinsfile、server_rust/Jenkinsfile、server_admin_ui/Jenkinsfile。提交自动验证可将现有 Gitea push webhook 指向这些现有任务；仓库代码不会自动配置 Jenkins/Gitea，未核 webhook 前不能声称自动触发已上线。不使用 pollSCM。

NodeJS installation 名称统一为 `v26`，作业统一保留最近 20 条构建记录与 10 条归档产物（`buildDiscarder`）。远程发布改为 `withCredentials(us_1_2243_root)` + `server_data/dev_tools/deploy_ci_ssh.sh`（复用固定公钥 `server_data/demo_deploy/jenkins_known_hosts`、`ControlMaster` 与 `rsync`/`scp` 传输），不再依赖旧 Publish Over SSH 插件。新的流程不调用 Copy Artifact 或 Pipeline Utility Steps，不依赖 copyArtifacts、lastSuccessful、specific、readJSON。清单全部由 Node 处理，Jenkins 仅接收已校验的普通字符串，不构造 Groovy JSON 解析器或跨 step 保留 LazyMap。Jenkinsfile_ci 可作为可选的仅验证入口，手动启动它也不会发布，但无需为日常发布另建这个任务。

CI 执行节点沿用 Docker BuildKit、zstd、Node LTS 和 pnpm；检查及镜像构建需要可下载锁定依赖和已有基础镜像。Go、Nest、Rust 的构建/测试在 CI 镜像构建阶段完成，生产端仅 docker load。Nest 固定 Node LTS 和 pnpm，包含同次构建的管理前端；旧 deploy_bun.sh 不作修改。前端沿用原站点清理与替换方式，不改证书或 nginx 配置。服务器配置、数据库初始化政策、共享上传目录和蓝绿回退沿用对应部署脚本。

Go/Rust 的 CI 专用镜像从仓库根上下文以 -f server_go/Dockerfile_ci 或 -f server_rust/Dockerfile_ci 构建，专属 Dockerfile_ci.dockerignore 白名单包含原测试必需的共享 DDL/fixtures，排除生产配置及本机缓存。测试资料只进入 builder，不进入最终运行镜像。Nest 的 server/Dockerfile_ci 沿用组件上下文，专供新的 Node/pnpm 验证构建。三端原 Dockerfile 继续用于既有 demo/source 部署消费者，不改变其上下文及构建行为。

## 验证范围

Windows Node 可运行 node --test server_data/dev_tools/ci_artifact.test.mjs，覆盖真实归档、摘要/身份校验、路径拒绝以及缓存未命中、命中、损坏重建。ci_pipeline_test.groovy 可通过已有 Groovy jar 执行，运行实际八个流水线源码的原因分支，确认手动才发布、push/upstream及仅验证入口不发布；这不是实际 Jenkins 插件验收。

Linux 镜像构建、Jenkins 执行节点、webhook 和目标机启动属于独立环境验收。本次源码修改没有部署、重启、数据库写入或 Jenkins 配置操作。
