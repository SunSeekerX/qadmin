import { it, expect } from 'vitest'
import { createProfileDownload } from '../../../server_admin_ui/src/admin/views/monitor/diagnostics/profile_download.js'

it('downloads Go pprof as the original bytes, not a JSON string', async () => {
  const source = Uint8Array.from([0x1f, 0x8b, 0x08, 0, 255, 128])
  const { blob, extension } = createProfileDownload({ raw: Buffer.from(source).toString('base64'), rawEncoding: 'base64', rawFormat: 'pprof' })
  expect(extension).toBe('pprof')
  expect(new Uint8Array(await blob.arrayBuffer())).toEqual(source)
})
it('keeps V8 profiles as cpuprofile JSON', async () => {
  const raw = { nodes: [], samples: [1, 2] }
  const { blob, extension } = createProfileDownload({ raw })
  expect(extension).toBe('cpuprofile')
  expect(JSON.parse(await blob.text())).toEqual(raw)
})
