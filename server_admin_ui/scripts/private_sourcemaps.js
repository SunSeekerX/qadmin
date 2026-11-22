import fs from 'node:fs/promises'
import path from 'node:path'
import { createHash, randomUUID } from 'node:crypto'

const hash = content => createHash('sha256').update(content).digest('hex')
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

// Keep hidden production maps and exact generated code outside the deployable dist tree.
export const archiveSourceMaps = async ({ outputDirectory, archiveRoot, release, buildId }) => {
  const output = path.resolve(outputDirectory)
  const destination = path.resolve(archiveRoot, safeSegment(release), safeSegment(buildId))
  const relativeArchive = path.relative(output, destination)
  if (!relativeArchive || !relativeArchive.startsWith('..' + path.sep) && relativeArchive !== '..') throw new Error('Source-map archive must be outside the deployed output')
  const maps = (await filesUnder(output)).filter(file => file.endsWith('.map'))
  if (!maps.length) throw new Error('Production build produced no source maps')
  const artifacts = []
  for (const mapFile of maps) {
    const generatedFile = mapFile.slice(0, -4)
    const [map, generated] = await Promise.all([fs.readFile(mapFile), fs.readFile(generatedFile)])
    JSON.parse(map.toString('utf8'))
    const asset = path.relative(output, generatedFile).split(path.sep).join('/')
    const mapPath = asset + '.map'
    const archivedGenerated = path.join(destination, asset)
    await fs.mkdir(path.dirname(archivedGenerated), { recursive: true })
    await Promise.all([fs.writeFile(archivedGenerated, generated), fs.writeFile(archivedGenerated + '.map', map)])
    artifacts.push({ asset, map: mapPath, sha256: hash(generated), mapSha256: hash(map) })
  }
  const manifest = { formatVersion: 1, release, buildId, createdAt: new Date().toISOString(), assets: artifacts }
  await fs.writeFile(path.join(destination, 'manifest.json'), JSON.stringify(manifest, null, 2) + '\n')
  // Only remove files after the private archive is complete; any failure rejects the build.
  for (const file of maps) for (const suffix of ['', '.gz', '.br']) await fs.rm(file + suffix, { force: true })
  return { directory: destination, manifest }
}

export const privateSourceMapsPlugin = ({ release }) => {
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
      const { directory, manifest } = await archiveSourceMaps({ outputDirectory, archiveRoot, release, buildId })
      console.log(`[Source maps] ${manifest.assets.length} artifacts archived: ${directory} (not deployed)`)
    },
  }
}
