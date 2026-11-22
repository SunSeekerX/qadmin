import assert from 'node:assert/strict'
import fs from 'node:fs/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from 'node:child_process'
import { test } from 'node:test'
import { build } from 'vite'
import { SourceMapConsumer } from 'source-map-js'
import { archiveSourceMaps, privateSourceMapsPlugin } from './private_sourcemaps.js'
import { symbolicate } from './symbolicate.mjs'

const repoRoot = fileURLToPath(new URL('../../', import.meta.url))
const taskRoot = path.join(repoRoot, '.agent_tmp', '20261102_frontend_sourcemaps')

test('real production Vite maps are private, checksum-bound and resolve both browser and LoAF locations', async () => {
  await fs.mkdir(taskRoot, { recursive: true })
  const root = await fs.mkdtemp(path.join(taskRoot, 'run-'))
  const readme = '# Frontend source-map verification\n\nDate: 2026-11-02. Purpose: isolated real Vite production bundle and symbolication evidence. Reuse: Windows Node --test server_admin_ui/scripts/private_sourcemaps.test.mjs. No production or existing development data touched.\n'
  await fs.writeFile(path.join(root, 'README.md'), readme + '\nResult: running; not production verification.\n')
  await fs.writeFile(path.join(root, 'index.html'), '<script type="module" src="/entry.js"></script>')
  await fs.writeFile(path.join(root, 'entry.js'), 'const factor = 7\nfunction calculate(input) {\n  return input * factor\n}\nwindow.testResult = calculate(6)\n')
  await build({
    configFile: false, root, mode: 'production', logLevel: 'warn',
    plugins: [privateSourceMapsPlugin({ release: 'fixture-release' })],
    build: { outDir: 'dist', sourcemap: 'hidden', minify: true },
  })
  const versions = await fs.readdir(path.join(root, '.sourcemaps', 'fixture-release'))
  assert.equal(versions.length, 1)
  const archive = path.join(root, '.sourcemaps', 'fixture-release', versions[0])
  const manifest = JSON.parse(await fs.readFile(path.join(archive, 'manifest.json'), 'utf8'))
  assert.ok(manifest.assets.length > 0)
  const js = manifest.assets.find(entry => entry.asset.endsWith('.js'))
  assert.ok(js)
  const generated = await fs.readFile(path.join(archive, js.asset), 'utf8')
  assert.equal(generated.includes('sourceMappingURL='), false)
  await assert.rejects(fs.access(path.join(root, 'dist', js.map)))
  assert.equal(await fs.readFile(path.join(root, 'dist', js.asset), 'utf8'), generated)
  const map = JSON.parse(await fs.readFile(path.join(archive, js.map), 'utf8'))
  const consumer = new SourceMapConsumer(map)
  let mapping
  consumer.eachMapping(item => { if (!mapping && item.source?.endsWith('entry.js') && item.originalLine === 3) mapping = item })
  assert.ok(mapping, 'the minified bundle preserves a real mapping to calculate()')
  const input = { archive, asset: `https://example.test/${js.asset}?cache=ignored`, line: mapping.generatedLine, column: mapping.generatedColumn + 1 }
  const location = await symbolicate(input)
  assert.equal(location.original.line, 3)
  assert.equal(location.original.source.endsWith('entry.js'), true)
  assert.match(location.sourceLine, /return input \* factor/)
  const lines = generated.split('\n')
  const offset = lines.slice(0, mapping.generatedLine - 1).reduce((sum, line) => sum + line.length + 1, 0) + mapping.generatedColumn
  const byOffset = await symbolicate({ archive, asset: js.asset, offset })
  assert.deepEqual(byOffset.original, location.original)
  const cli = spawnSync(process.execPath, [fileURLToPath(new URL('./symbolicate.mjs', import.meta.url)), '--archive', archive, '--asset', js.asset, '--offset', String(offset), '--json'], { encoding: 'utf8' })
  assert.equal(cli.status, 0, cli.stderr)
  assert.equal(JSON.parse(cli.stdout).original.line, 3)
  await assert.rejects(symbolicate({ archive, asset: '/not-this-release.js', line: 1, column: 1 }), /exactly one/)
  await assert.rejects(symbolicate({ archive, asset: js.asset, offset: generated.length + 1 }), /inside the generated/)
  await assert.rejects(symbolicate({ ...input, offset }), /not both/)
  await fs.appendFile(path.join(archive, js.asset), '\n//tampered')
  await assert.rejects(symbolicate({ ...input }), /checksum mismatch/)
  await fs.writeFile(path.join(archive, js.asset), generated)
  await assert.rejects(archiveSourceMaps({ outputDirectory: path.join(root, 'dist'), archiveRoot: path.join(root, 'dist', 'private'), release: 'x', buildId: 'y' }), /outside/)
  await fs.writeFile(path.join(root, 'README.md'), readme + '\nResult: PASS real hidden-map archive, no public maps or sourceMappingURL, exact generated asset retained, line/column and UTF-16 offset mapping, CLI output, wrong release/offset and checksum rejection. Source maps restored after tamper check.\n')
  console.log('Source-map evidence:', root)
})
