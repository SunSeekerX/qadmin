import { createHash } from 'node:crypto'
import { createReadStream } from 'node:fs'
import fs from 'node:fs/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from 'node:child_process'

const root = fileURLToPath(new URL('../../', import.meta.url))
const DEFAULT_CACHE_KEEP = 5
const detectTool = (cmd, args, matcher) => {
  const res = spawnSync(cmd, args, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] })
  return !res.error && res.status === 0 && (!matcher || matcher(res.stdout))
}
const isGnuTar = detectTool('tar', ['--version'], out => out.includes('GNU tar'))
const hasPigz = detectTool('pigz', ['--version'])
const compressArgs = (archive, payload, expected) => (
  isGnuTar
    ? [`--use-compress-program=${hasPigz ? 'pigz -1' : 'gzip -1'}`, '-cf', archive, '-C', payload, ...expected]
    : ['-czf', archive, '-C', payload, ...expected]
)
const decompressArgs = (flag, archive, extra = []) => (
  isGnuTar && hasPigz
    ? ['--use-compress-program=pigz -d', flag, archive, ...extra]
    : [flag.replace('-', '-z'), archive, ...extra]
)
const components = new Map([
  ['server_go', ['qadmin_go.tar.zst', 'deploy.sh']],
  ['server', ['qadmin_nest.tar.zst', 'deploy.sh']],
  ['server_rust', ['qadmin_rust.tar.zst', 'deploy.sh']],
  ['server_admin_ui', ['dist.tar.gz', 'deploy.sh']],
])
const digest = async file => {
  const hash = createHash('sha256')
  for await (const chunk of createReadStream(file)) hash.update(chunk)
  return hash.digest('hex')
}
const regular = async file => {
  const info = await fs.lstat(file)
  if (!info.isFile() || info.isSymbolicLink()) throw new Error(`不是普通制品文件：${path.basename(file)}`)
  return info
}
const run = (args, cwd, env = process.env) => {
  const result = spawnSync('tar', args, { cwd, env, encoding: 'utf8', maxBuffer: 8 * 1024 * 1024 })
  if (result.error || result.status !== 0) throw new Error(`归档处理失败：${result.error?.message || result.stderr || result.status}`)
  return result.stdout
}
const identity = (component, job, build) => {
  if (!components.has(component) || !job || /[\r\n\0]/.test(job) || !/^[1-9][0-9]*$/.test(build || '')) throw new Error('组件、CI 任务或构建编号不合法')
}
const assertMembers = (members, expected) => {
  const names = members.trim().split(/\r?\n/).map(name => name.replace(/^\.\//, ''))
  if (names.length !== expected.length || new Set(names).size !== names.length || names.some(name => !expected.includes(name))) throw new Error('发布归档条目与组件不匹配')
}
const metadata = async (directory, name) => ({ path: name, bytes: (await regular(path.join(directory, name))).size, sha256: await digest(path.join(directory, name)) })
const readManifest = async directory => {
  const file = path.join(directory, 'ci_manifest.json')
  if ((await regular(file)).size > 64 * 1024) throw new Error('CI 清单过大')
  return JSON.parse(await fs.readFile(file, 'utf8'))
}

export const packArtifact = async (component, directory, payload, environment = process.env) => {
  const job = environment.JOB_NAME, build = environment.BUILD_NUMBER, commit = environment.GIT_COMMIT
  identity(component, job, build)
  if (!/^[a-f0-9]{40}$/.test(commit || '')) throw new Error('缺少本次完整 Git 提交身份')
  const expected = components.get(component)
  const names = await fs.readdir(payload)
  if (names.length !== expected.length || names.some(name => !expected.includes(name))) throw new Error('发布目录包含未声明文件')
  const payloadFiles = await Promise.all(expected.map(name => metadata(payload, name)))
  await fs.mkdir(directory, { recursive: true })
  const archive = path.join(directory, 'release.tar.gz')
  run(compressArgs(archive, payload, expected), root, isGnuTar ? process.env : { ...process.env, GZIP: '-1' })
  const files = [await metadata(directory, 'release.tar.gz')]
  const manifest = { schema_version: 1, project: 'qadmin', component, commit, ci_job: job, ci_build: build,
    checks_passed: true, files, payload_files: payloadFiles,
    image_tag: component === 'server_admin_ui' ? null : `ci_${build}_${commit.slice(0, 12)}` }
  await fs.writeFile(path.join(directory, 'ci_manifest.json'), JSON.stringify(manifest, null, 2) + '\n')
  await fs.writeFile(path.join(directory, 'SHA256SUMS'), `${files[0].sha256}  release.tar.gz\n`)
  console.log(`[ci_artifact] 已验证并封存 ${component} | CI #${build} | ${commit.slice(0, 12)}`)
  return manifest
}

export const verifyArtifact = async (component, directory, job, build) => {
  identity(component, job, build)
  const manifest = await readManifest(directory)
  if (manifest.schema_version !== 1 || manifest.project !== 'qadmin' || manifest.component !== component ||
      manifest.ci_job !== job || manifest.ci_build !== build || manifest.checks_passed !== true || !/^[a-f0-9]{40}$/.test(manifest.commit || '')) throw new Error('CI 产物来源、组件或验证状态不匹配')
  if (!Array.isArray(manifest.files) || manifest.files.length !== 1 || manifest.files[0].path !== 'release.tar.gz') throw new Error('CI 归档清单格式不合法')
  const actual = await metadata(directory, 'release.tar.gz'), expected = manifest.files[0]
  if (actual.bytes !== expected.bytes || actual.sha256 !== expected.sha256) throw new Error('CI 归档大小或 SHA256 不匹配')
  const sums = path.join(directory, 'SHA256SUMS')
  if ((await regular(sums)).size > 1024 || (await fs.readFile(sums, 'utf8')).trim() !== `${actual.sha256}  release.tar.gz`) throw new Error('CI 校验文件不匹配')
  const names = components.get(component)
  if (!Array.isArray(manifest.payload_files) || manifest.payload_files.length !== names.length ||
      new Set(manifest.payload_files.map(file => file.path)).size !== names.length || manifest.payload_files.some(file => !names.includes(file.path))) throw new Error('组件内容清单不匹配')
  if (component !== 'server_admin_ui' && manifest.image_tag !== `ci_${build}_${manifest.commit.slice(0, 12)}`) throw new Error('镜像身份不匹配')
  assertMembers(run(decompressArgs('-tf', path.join(directory, actual.path)), root), names)
  const kinds = run(decompressArgs('-tvf', path.join(directory, actual.path)), root).trim().split(/\r?\n/)
  if (kinds.length !== names.length || kinds.some(line => !line.startsWith('-'))) throw new Error('发布归档只允许普通文件，不接受链接或特殊条目')
  return manifest
}

export const prepareArtifact = async (component, directory, job, build) => {
  const manifest = await verifyArtifact(component, directory, job, build)
  const prepared = path.join(directory, 'prepared')
  await fs.mkdir(prepared)
  run(decompressArgs('-xf', path.join(directory, 'release.tar.gz'), ['-C', prepared]), root)
  const verified = await Promise.all(manifest.payload_files.map(async expected => ({ expected, actual: await metadata(prepared, expected.path) })))
  for (const { expected, actual } of verified) {
    if (actual.bytes !== expected.bytes || actual.sha256 !== expected.sha256) throw new Error('解压后的组件文件校验失败')
  }
  await fs.writeFile(path.join(prepared, 'SHA256SUMS'), manifest.payload_files.map(file => `${file.sha256}  ${file.path}\n`).join(''))
  console.log(`[ci_artifact] 可发布 ${component} | CI #${build} | commit ${manifest.commit} | 不重测、不重新构建`)
  return manifest
}

export const ensureCachedArtifact = async (component, cacheRoot, environment = process.env, builder) => {
  identity(component, environment.JOB_NAME, environment.BUILD_NUMBER)
  const commit = environment.GIT_COMMIT
  if (!/^[a-f0-9]{40}$/.test(commit || '')) throw new Error('缺少本次完整提交身份')
  const parent = path.resolve(cacheRoot, component), destination = path.join(parent, commit)
  for (const directory of [path.resolve(cacheRoot), parent]) {
    await fs.mkdir(directory, { recursive: true })
    const info = await fs.lstat(directory)
    if (!info.isDirectory() || info.isSymbolicLink()) throw new Error('CI 缓存目录不能是链接或普通文件')
  }
  try {
    const cachedDirectory = await fs.lstat(destination)
    if (!cachedDirectory.isDirectory() || cachedDirectory.isSymbolicLink()) throw new Error('当前提交缓存不是普通目录')
    const manifest = await readManifest(destination)
    const checked = await verifyArtifact(component, destination, environment.JOB_NAME, manifest.ci_build)
    if (checked.commit !== commit) throw new Error('缓存提交不匹配')
    console.log(`[ci_artifact] 当前提交的验证缓存命中 | ${component} | ${commit.slice(0, 12)}`)
    return { directory: destination, manifest: checked, reused: true }
  } catch (error) {
    if (error.code !== 'ENOENT') console.log(`[ci_artifact] 当前提交缓存校验失败，将重新构建：${error.message}`)
    await fs.rm(destination, { recursive: true, force: true })
  }
  const temporary = await fs.mkdtemp(path.join(parent, `.building_${commit}_`))
  try {
    await builder(temporary)
    const manifest = await verifyArtifact(component, temporary, environment.JOB_NAME, environment.BUILD_NUMBER)
    if (manifest.commit !== commit) throw new Error('新制品与本次提交不匹配，未封存')
    await fs.rename(temporary, destination)
    const configured = Number.parseInt(environment.CI_CACHE_KEEP_COUNT || '', 10)
    const keepCount = Number.isInteger(configured) && configured >= 1 ? configured : DEFAULT_CACHE_KEEP
    const entries = await fs.readdir(parent, { withFileTypes: true }).catch(() => [])
    const cachedCommits = []
    for (const entry of entries) {
      if (!entry.isDirectory() || !/^[a-f0-9]{40}$/.test(entry.name)) continue
      const full = path.join(parent, entry.name)
      try { cachedCommits.push({ name: entry.name, path: full, mtimeMs: (await fs.stat(full)).mtimeMs }) } catch { /* ignore */ }
    }
    cachedCommits.sort((a, b) => b.mtimeMs - a.mtimeMs)
    let kept = 0
    for (const item of cachedCommits) {
      if (item.name === commit || kept < keepCount) { kept++; continue }
      await fs.rm(item.path, { recursive: true, force: true })
    }
    console.log(`[ci_artifact] 当前提交已验证并原子封存 | ${component} | ${commit.slice(0, 12)}`)
    return { directory: destination, manifest, reused: false }
  } catch (error) {
    await fs.rm(temporary, { recursive: true, force: true })
    throw error
  }
}

const materializeCachedArtifact = async (component, cacheRoot, output, environment) => {
  const cached = await ensureCachedArtifact(component, cacheRoot, environment, directory => {
    const result = spawnSync('bash', ['server_data/dev_tools/build_ci.sh', component], {
      cwd: root, env: { ...environment, CI_ARTIFACT_DIR: directory }, stdio: 'inherit',
    })
    if (result.error || result.status !== 0) throw new Error(`验证构建失败：${result.error?.message || result.status}`)
  })
  if (path.resolve(output) === path.resolve(cached.directory)) throw new Error('本次输出不能覆盖缓存')
  await fs.rm(output, { recursive: true, force: true })
  await fs.mkdir(output, { recursive: true })
  for (const name of ['ci_manifest.json', 'release.tar.gz', 'SHA256SUMS']) await fs.copyFile(path.join(cached.directory, name), path.join(output, name))
  await verifyArtifact(component, output, environment.JOB_NAME, cached.manifest.ci_build)
  return cached
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const [operation, component, input, jobOrPayload, build] = process.argv.slice(2)
  try {
    if (operation === 'pack') await packArtifact(component, path.resolve(input), path.resolve(jobOrPayload))
    else if (operation === 'prepare') await prepareArtifact(component, path.resolve(input), jobOrPayload, build)
    else if (operation === 'ensure') await materializeCachedArtifact(component, path.resolve(input), path.resolve(jobOrPayload), process.env)
    else if (operation === 'prepare-current') {
      const manifest = await readManifest(path.resolve(input))
      if (manifest.commit !== process.env.GIT_COMMIT) throw new Error('本次输出提交不匹配')
      await prepareArtifact(component, path.resolve(input), process.env.JOB_NAME, manifest.ci_build)
    } else if (operation === 'describe') {
      const manifest = await readManifest(path.resolve(input))
      identity(component, process.env.JOB_NAME, manifest.ci_build)
      if (manifest.project !== 'qadmin' || manifest.component !== component || manifest.commit !== process.env.GIT_COMMIT ||
          manifest.ci_job !== process.env.JOB_NAME || manifest.checks_passed !== true) throw new Error('当前制品身份不匹配')
      const imageTag = component === 'server_admin_ui' ? 'static' : `ci_${manifest.ci_build}_${manifest.commit.slice(0, 12)}`
      if (component !== 'server_admin_ui' && manifest.image_tag !== imageTag) throw new Error('镜像身份不匹配')
      process.stdout.write(`${manifest.commit}\n${manifest.ci_build}\n${imageTag}\n`)
    } else throw new Error('用法：ci_artifact.mjs pack/prepare/ensure/prepare-current 组件 制品目录 ...')
  } catch (error) { console.error(`[ci_artifact] ${error.message}`); process.exitCode = 1 }
}
