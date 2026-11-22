import fs from 'node:fs/promises'
import path from 'node:path'
import { pathToFileURL } from 'node:url'
import { createHash } from 'node:crypto'
import { SourceMapConsumer } from 'source-map-js'

const sha256 = content => createHash('sha256').update(content).digest('hex')
const inside = (root, relative) => {
  const target = path.resolve(root, relative)
  const distance = path.relative(root, target)
  if (!distance || distance === '..' || distance.startsWith('..' + path.sep) || path.isAbsolute(distance)) throw new Error('Artifact path escapes the archive')
  return target
}

export const symbolicate = async ({ archive, asset, line, column, offset }) => {
  const root = path.resolve(archive)
  const manifest = JSON.parse(await fs.readFile(path.join(root, 'manifest.json'), 'utf8'))
  if (manifest.formatVersion !== 1 || !Array.isArray(manifest.assets)) throw new Error('Unsupported source-map manifest')
  let pathname = String(asset).replace(/\\/g, '/')
  try { pathname = new URL(pathname, 'https://source-map.invalid').pathname } catch { /* Match a local artifact path below. */ }
  const matches = manifest.assets.filter(entry => pathname === entry.asset || pathname.endsWith('/' + entry.asset))
  if (matches.length !== 1) throw new Error('Asset must identify exactly one file in this release archive')
  const entry = matches[0]
  const [generatedBytes, mapBytes] = await Promise.all([fs.readFile(inside(root, entry.asset)), fs.readFile(inside(root, entry.map))])
  if (sha256(generatedBytes) !== entry.sha256 || sha256(mapBytes) !== entry.mapSha256) throw new Error('Source-map archive checksum mismatch')
  const generated = generatedBytes.toString('utf8')
  let generatedLine, generatedColumn
  if (offset != null) {
    if (line != null || column != null) throw new Error('Choose --offset or --line/--column, not both')
    const position = Number(offset)
    if (!Number.isSafeInteger(position) || position < 0 || position >= generated.length) throw new Error('Offset must be a zero-based UTF-16 character position inside the generated file')
    const prefix = generated.slice(0, position)
    generatedLine = prefix.split('\n').length
    generatedColumn = position - (prefix.lastIndexOf('\n') + 1)
  } else {
    generatedLine = Number(line)
    const humanColumn = Number(column)
    if (!Number.isSafeInteger(generatedLine) || generatedLine < 1 || !Number.isSafeInteger(humanColumn) || humanColumn < 1) throw new Error('Browser --line and --column are both one-based positive integers')
    generatedColumn = humanColumn - 1
    const lines = generated.split('\n')
    if (generatedLine > lines.length || generatedColumn > lines[generatedLine - 1].length) throw new Error('Generated location is outside this asset')
  }
  const consumer = new SourceMapConsumer(JSON.parse(mapBytes.toString('utf8')))
  const original = consumer.originalPositionFor({ line: generatedLine, column: generatedColumn })
  if (!original.source || original.line == null) throw new Error('No source mapping exists at the selected generated location')
  const content = consumer.sourceContentFor(original.source, true)
  return {
    release: manifest.release, buildId: manifest.buildId, asset: entry.asset,
    generated: { line: generatedLine, column: generatedColumn + 1 },
    original: { source: original.source, line: original.line, column: original.column + 1, name: original.name },
    sourceLine: content?.split('\n')[original.line - 1] ?? null,
  }
}

const usage = 'node scripts/symbolicate.mjs --archive .sourcemaps/<release>/<build-id> --asset <script URL/path> (--line <1-based> --column <1-based> | --offset <LoAF charPosition>) [--json]'
if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
  try {
    const input = {}
    for (let index = 2; index < process.argv.length; index++) {
      const key = process.argv[index]
      if (key === '--json') input.json = true
      else if (['--archive', '--asset', '--line', '--column', '--offset'].includes(key) && process.argv[index + 1] && !process.argv[index + 1].startsWith('--')) input[key.slice(2)] = process.argv[++index]
      else throw new Error(usage)
    }
    if (!input.archive || !input.asset) throw new Error(usage)
    const result = await symbolicate(input)
    if (input.json) console.log(JSON.stringify(result, null, 2))
    else {
      console.log(`${result.release} / ${result.buildId}: ${result.asset}:${result.generated.line}:${result.generated.column}`)
      console.log(`→ ${result.original.source}:${result.original.line}:${result.original.column}${result.original.name ? ' (' + result.original.name + ')' : ''}`)
      if (result.sourceLine != null) console.log(result.sourceLine)
    }
  } catch (error) { console.error(error.message); process.exitCode = 1 }
}
