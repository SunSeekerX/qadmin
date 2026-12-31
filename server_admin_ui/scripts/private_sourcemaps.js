import fs from 'node:fs/promises'
import path from 'node:path'
import { createHash, randomUUID } from 'node:crypto'

const hash = content => createHash('sha256').update(content).digest('hex')
const DEFAULT_CONCURRENCY = 16
const DEFAULT_KEEP_ARCHIVES = 5

const safeSegment = value => {
  const segment = String(value).replace(/[^A-Za-z0-9_.-]/g, '_').slice(0, 128)
  if (!segment || segment === '.' || segment === '..') throw new Error('Invalid source-map release/build identifier')
  return segment
}

const filesUnder = async directory => {
  const files = []
  for (const entry of await fs.readdir(directory, { withFileTypes: true })) {
    const location = path.join(directory, entry.name)
    if (entry.isDirectory()) files.push(...await filesUnder(location))
    else if (entry.isFile()) files.push(location)
  }
  return files
}

const runBounded = async (items, limit, worker) => {
  const results = new Array(items.length)
  let nextIndex = 0
  const workers = Array.from({ length: Math.min(limit, items.length) }, async () => {
    while (true) {
      const current = nextIndex++
      if (current >= items.length) return
      results[current] = await worker(items[current], current)
    }
  })
  await Promise.all(workers)
  return results
}

export const pruneSourceMapArchives = async (archiveRoot, keepCount = DEFAULT_KEEP_ARCHIVES, preserveDir = '') => {
  if (!Number.isInteger(keepCount) || keepCount < 1) return 0
  const root = path.resolve(archiveRoot)
  const preserve = preserveDir ? path.resolve(preserveDir) : ''
  let releaseEntries
  try {
    releaseEntries = await fs.readdir(root, { withFileTypes: true })
  } catch {
    return 0
  }
  const builds = []
  for (const relEntry of releaseEntries) {
    if (!relEntry.isDirectory()) continue
    const relPath = path.join(root, relEntry.name)
    let buildEntries
    try {
      buildEntries = await fs.readdir(relPath, { withFileTypes: true })
    } catch {
      continue
    }
    for (const bEntry of buildEntries) {
      if (!bEntry.isDirectory()) continue
      const buildPath = path.join(relPath, bEntry.name)
      try {
        const stat = await fs.stat(buildPath)
        builds.push({ path: buildPath, parent: relPath, mtimeMs: stat.mtimeMs })
      } catch {
        // Ignore entries removed concurrently.
      }
    }
  }
  builds.sort((a, b) => b.mtimeMs - a.mtimeMs)
  let kept = 0
  let removed = 0
  const touchedParents = new Set()
  for (const item of builds) {
    if (preserve && path.resolve(item.path) === preserve) {
      kept++
      continue
    }
    if (kept < keepCount) {
      kept++
      continue
    }
    await fs.rm(item.path, { recursive: true, force: true })
    touchedParents.add(item.parent)
    removed++
  }
  for (const parent of touchedParents) {
    try {
      const remaining = await fs.readdir(parent)
      if (remaining.length === 0) await fs.rmdir(parent)
    } catch {
      // Ignore non-empty or already removed parent directories.
    }
  }
  return removed
}

// Keep hidden production maps and exact generated code outside the deployable dist tree.
export const archiveSourceMaps = async ({ outputDirectory, archiveRoot, release, buildId, keepArchives = DEFAULT_KEEP_ARCHIVES }) => {
  const output = path.resolve(outputDirectory)
  const destination = path.resolve(archiveRoot, safeSegment(release), safeSegment(buildId))
  const relativeArchive = path.relative(output, destination)
  if (!relativeArchive || (!relativeArchive.startsWith('..' + path.sep) && relativeArchive !== '..')) {
    throw new Error('Source-map archive must be outside the deployed output')
  }
  const maps = (await filesUnder(output)).filter(file => file.endsWith('.map')).sort()
  if (!maps.length) throw new Error('Production build produced no source maps')

  const createdDirs = new Set()
  const ensureDir = async dir => {
    if (createdDirs.has(dir)) return
    await fs.mkdir(dir, { recursive: true })
    createdDirs.add(dir)
  }

  const artifacts = await runBounded(maps, DEFAULT_CONCURRENCY, async mapFile => {
    const generatedFile = mapFile.slice(0, -4)
    const [map, generated] = await Promise.all([fs.readFile(mapFile), fs.readFile(generatedFile)])
    JSON.parse(map.toString('utf8'))
    const asset = path.relative(output, generatedFile).split(path.sep).join('/')
    const mapPath = asset + '.map'
    const archivedGenerated = path.join(destination, asset)
    await ensureDir(path.dirname(archivedGenerated))
    await Promise.all([fs.writeFile(archivedGenerated, generated), fs.writeFile(archivedGenerated + '.map', map)])
    return { asset, map: mapPath, sha256: hash(generated), mapSha256: hash(map) }
  })

  const manifest = { formatVersion: 1, release, buildId, createdAt: new Date().toISOString(), assets: artifacts }
  await ensureDir(destination)
  await fs.writeFile(path.join(destination, 'manifest.json'), JSON.stringify(manifest, null, 2) + '\n')
  // Only remove files after the private archive is complete; any failure rejects the build.
  await runBounded(maps, DEFAULT_CONCURRENCY, async file => {
    await Promise.all(['', '.gz', '.br'].map(suffix => fs.rm(file + suffix, { force: true })))
  })
  const pruned = await pruneSourceMapArchives(archiveRoot, keepArchives, destination)
  return { directory: destination, manifest, pruned }
}

export const privateSourceMapsPlugin = ({ release, keepArchives = DEFAULT_KEEP_ARCHIVES }) => {
  let outputDirectory, archiveRoot, written = false
  const buildId = process.env.BUILD_NUMBER || `local-${Date.now()}-${randomUUID().slice(0, 8)}`
  return {
    name: 'private-production-sourcemaps', apply: 'build', enforce: 'post',
    configResolved(config) {
      outputDirectory = path.resolve(config.root, config.build.outDir)
      archiveRoot = path.resolve(config.root, '.sourcemaps')
    },
    writeBundle() { written = true },
    async closeBundle() {
      if (!written) return
      const { directory, manifest, pruned } = await archiveSourceMaps({ outputDirectory, archiveRoot, release, buildId, keepArchives })
      const prunedSuffix = pruned > 0 ? `, pruned ${pruned} old` : ''
      console.log(`[Source maps] ${manifest.assets.length} artifacts archived: ${directory} (not deployed${prunedSuffix})`)
    },
  }
}
