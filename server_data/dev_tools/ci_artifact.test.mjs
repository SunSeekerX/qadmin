import assert from 'node:assert/strict'
import fs from 'node:fs/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { createHash } from 'node:crypto'
import { gzipSync } from 'node:zlib'
import { test } from 'node:test'

import { ensureCachedArtifact, packArtifact, prepareArtifact, verifyArtifact } from './ci_artifact.mjs'

const fixture = async () => {
  const taskRoot = fileURLToPath(new URL('../../.agent_tmp/20261113_ci_artifact/', import.meta.url))
  await fs.mkdir(taskRoot, { recursive: true })
  await fs.writeFile(path.join(taskRoot, 'README.md'), '# CI 制品验证\n\n用途：隔离制品绑定、摘要与路径测试。复用：Windows Node --test server_data/dev_tools/ci_artifact.test.mjs。未运行 Jenkins、镜像或生产部署。\n')
  const directory = await fs.mkdtemp(path.join(taskRoot, 'run_'))
  const payload = path.join(directory, 'payload'), artifact = path.join(directory, 'ci_artifacts')
  await fs.mkdir(payload)
  await fs.writeFile(path.join(payload, 'qadmin_go.tar.zst'), 'original verified image bytes')
  await fs.writeFile(path.join(payload, 'deploy.sh'), '#!/bin/sh\nexit 0\n')
  const environment = { JOB_NAME: 'qadmin_go_ci', BUILD_NUMBER: '7', GIT_COMMIT: 'a'.repeat(40) }
  await packArtifact('server_go', artifact, payload, environment)
  return { directory, payload, artifact }
}

test('same CI bytes and its deployment script are promoted without rebuilding', async t => {
  const { directory, artifact, payload } = await fixture()
  t.after(() => fs.rm(directory, { recursive: true, force: true }))
  const value = await prepareArtifact('server_go', artifact, 'qadmin_go_ci', '7')
  assert.equal(value.image_tag, 'ci_7_aaaaaaaaaaaa')
  for (const name of ['qadmin_go.tar.zst', 'deploy.sh']) assert.deepEqual(await fs.readFile(path.join(artifact, 'prepared', name)), await fs.readFile(path.join(payload, name)))
})

test('wrong project/component/build and corrupt archives are rejected', async t => {
  const { directory, artifact } = await fixture()
  t.after(() => fs.rm(directory, { recursive: true, force: true }))
  await assert.rejects(verifyArtifact('server_go', artifact, 'qadmin_go_ci', '8'), /来源/)
  await assert.rejects(verifyArtifact('server_rust', artifact, 'qadmin_go_ci', '7'), /来源/)
  const filename = path.join(artifact, 'ci_manifest.json'), original = await fs.readFile(filename, 'utf8')
  const manifest = JSON.parse(original)
  manifest.checks_passed = false
  await fs.writeFile(filename, JSON.stringify(manifest))
  await assert.rejects(verifyArtifact('server_go', artifact, 'qadmin_go_ci', '7'), /验证状态/)
  manifest.checks_passed = true
  manifest.project = 'another'
  await fs.writeFile(filename, JSON.stringify(manifest))
  await assert.rejects(verifyArtifact('server_go', artifact, 'qadmin_go_ci', '7'), /来源/)
  await fs.writeFile(filename, original)
  await fs.appendFile(path.join(artifact, 'release.tar.gz'), 'changed')
  await assert.rejects(verifyArtifact('server_go', artifact, 'qadmin_go_ci', '7'), /SHA256/)
})

test('CI never seals additional configuration or undeclared files', async t => {
  const { directory, payload } = await fixture()
  t.after(() => fs.rm(directory, { recursive: true, force: true }))
  await fs.writeFile(path.join(payload, '.env.production'), 'fixture value')
  await assert.rejects(packArtifact('server_go', path.join(directory, 'extra'), payload, { JOB_NAME: 'qadmin_go_ci', BUILD_NUMBER: '9', GIT_COMMIT: 'b'.repeat(40) }), /未声明/)
})

test('even a checksum-consistent archive cannot introduce a traversal entry', async t => {
  const { directory, artifact } = await fixture()
  t.after(() => fs.rm(directory, { recursive: true, force: true }))
  const header = Buffer.alloc(512)
  header.write('../outside.txt', 0)
  header.write('0000644\0', 100)
  header.write('0000000\0', 108)
  header.write('0000000\0', 116)
  header.write('00000000001\0', 124)
  header.write('00000000000\0', 136)
  header.fill(32, 148, 156)
  header.write('0', 156)
  header.write('ustar\0', 257)
  const checksum = header.reduce((total, byte) => total + byte, 0).toString(8).padStart(6, '0')
  header.write(`${checksum}\0 `, 148)
  const archive = gzipSync(Buffer.concat([header, Buffer.from('x'), Buffer.alloc(511 + 1024)]))
  const sha256 = createHash('sha256').update(archive).digest('hex')
  await fs.writeFile(path.join(artifact, 'release.tar.gz'), archive)
  await fs.writeFile(path.join(artifact, 'SHA256SUMS'), `${sha256}  release.tar.gz\n`)
  const filename = path.join(artifact, 'ci_manifest.json'), manifest = JSON.parse(await fs.readFile(filename, 'utf8'))
  manifest.files[0] = { path: 'release.tar.gz', bytes: archive.length, sha256 }
  await fs.writeFile(filename, JSON.stringify(manifest))
  await assert.rejects(prepareArtifact('server_go', artifact, 'qadmin_go_ci', '7'), /归档条目/)
  await assert.rejects(fs.stat(path.join(artifact, 'prepared')), { code: 'ENOENT' })
})

test('current-commit cache builds on miss, reuses on hit and rebuilds a tampered entry', async t => {
  const { directory, payload } = await fixture()
  t.after(() => fs.rm(directory, { recursive: true, force: true }))
  const cache = path.join(directory, '.ci_verified')
  let calls = 0
  const environment = { JOB_NAME: 'qadmin_go', BUILD_NUMBER: '7', GIT_COMMIT: 'a'.repeat(40) }
  const build = target => { calls++; return packArtifact('server_go', target, payload, environment) }
  const first = await ensureCachedArtifact('server_go', cache, environment, build)
  assert.equal(first.reused, false)
  assert.equal(calls, 1)
  const nextEnvironment = { ...environment, BUILD_NUMBER: '8' }
  const reused = await ensureCachedArtifact('server_go', cache, nextEnvironment, () => { throw new Error('unexpected rebuild') })
  assert.equal(reused.reused, true)
  assert.equal(reused.manifest.ci_build, '7')
  await fs.appendFile(path.join(first.directory, 'release.tar.gz'), 'tampered')
  environment.BUILD_NUMBER = '9'
  const rebuilt = await ensureCachedArtifact('server_go', cache, environment, build)
  assert.equal(rebuilt.reused, false)
  assert.equal(rebuilt.manifest.ci_build, '9')
  assert.equal(calls, 2)
  const otherCommit = { ...environment, BUILD_NUMBER: '10', GIT_COMMIT: 'b'.repeat(40) }
  await assert.rejects(ensureCachedArtifact('server_go', cache, otherCommit, () => { throw new Error('fixture build failed') }), /fixture build failed/)
  assert.equal((await fs.readdir(path.join(cache, 'server_go'))).length, 1)
  assert.ok(await fs.stat(path.join(first.directory, 'ci_manifest.json')))
})

test('legacy component Docker contexts and dedicated CI root contexts both resolve their COPY inputs', async () => {
  const root = fileURLToPath(new URL('../../', import.meta.url))
  for (const component of ['server_go', 'server_rust', 'server']) {
    for (const ci of [false, true]) {
      const directory = path.join(root, component), filename = ci ? 'Dockerfile_ci' : 'Dockerfile'
      const context = ci && component !== 'server' ? root : directory
      const source = await fs.readFile(path.join(directory, filename), 'utf8')
      for (const line of source.split(/\r?\n/)) {
        if (!line.startsWith('COPY ') || line.startsWith('COPY --from=')) continue
        const fields = line.slice(5).trim().split(/\s+/)
        for (const input of fields.slice(0, -1)) assert.ok(await fs.stat(path.join(context, input)), `${component}/${filename} COPY ${input}`)
      }
      if (!ci) {
        if (component !== 'server') assert.ok(source.includes('COPY . .'))
        await assert.rejects(fs.stat(path.join(directory, 'Dockerfile.dockerignore')), { code: 'ENOENT' })
      } else if (component !== 'server') {
        assert.ok(source.includes('COPY tests/fixtures/ /tests/fixtures/'))
        const ignore = await fs.readFile(path.join(directory, 'Dockerfile_ci.dockerignore'), 'utf8')
        assert.ok(ignore.startsWith('**\n'))
        assert.ok(ignore.includes(`!${component}/`))
      } else {
        assert.ok(source.includes('RUN pnpm exec jest --runInBand'))
        assert.ok(source.includes('FROM node:24.16.0-alpine AS builder'))
      }
    }
  }
  const build = await fs.readFile(path.join(root, 'server_data/dev_tools/build_ci.sh'), 'utf8')
  assert.ok(build.includes('-f "$component/Dockerfile_ci"'))
  const demo = await fs.readFile(path.join(root, 'server_data/demo_deploy/Jenkinsfile.demo'), 'utf8')
  assert.ok(demo.includes('docker build ${conf.buildArgs} -t ${conf.image}:${BUILD_NUMBER} .'))
})
