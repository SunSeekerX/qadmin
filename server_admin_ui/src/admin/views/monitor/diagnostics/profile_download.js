// 保留各运行时的原生格式：Go 为 gzip/protobuf pprof，V8 为 JSON cpuprofile。
export const createProfileDownload = (profile) => {
  const isPprof = profile.rawFormat === 'pprof' && profile.rawEncoding === 'base64'
  const content = isPprof ? Uint8Array.from(atob(profile.raw), char => char.charCodeAt(0)) : JSON.stringify(profile.raw)
  return {
    blob: new Blob([content], { type: isPprof ? 'application/octet-stream' : 'application/json' }),
    extension: isPprof ? 'pprof' : 'cpuprofile',
  }
}
